#include <Core/Math/Float16.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <string.h>

// LaneUiRenderer의 머티리얼 값 읽기다(Docs/Design/UiToolkit 41.11절 12항). 렌더 lane 작업 하나가
// 그리고 비동기 readback을 건다. 작업의 결과는 공유하는 상태로 받고, 화소는
// RenderLane::TakeReadback으로 받는다.
namespace rocks::ui::detail {

// 요청 하나를 두 lane이 함께 본다. readback과 error는 렌더 lane이 쓴 뒤 done을 release로 세우고,
// 게임 lane은 done을 acquire로 읽은 뒤에만 읽는다.
struct UiMaterialReadState {
    uint64 readback = 0;
    ErrorCode error = ErrorCode::None;
    platform::Atomic<bool> done{false};
    // 게임 lane이 거두었다. 아직 그리지 않았으면 그리지 않는다.
    platform::Atomic<bool> cancelled{false};
};

struct UiMaterialReadTask {
    UiLaneRenderer* renderer = nullptr;
    SharedPtr<UiMaterialReadState> state;
    UiMaterialId material{};
    uint32 width = 0;
    uint32 height = 0;
    UiMaterialTime time{};
};

} // namespace rocks::ui::detail

ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiMaterialReadTask);

namespace rocks::ui {

namespace {

// RGBA16F 한 화소다.
constexpr usize ValueChannels = 4;
constexpr usize ValuePixelBytes = ValueChannels * sizeof(uint16);

void ReadMaterialOnLane(render::RenderLaneContext& context,
                        detail::UiMaterialReadTask& task) noexcept {
    detail::UiMaterialReadState& state = *task.state;
    if (state.cancelled.Load<platform::MemoryOrder::Acquire>()) {
        state.error = ErrorCode::Cancelled;
    } else {
        auto read = task.renderer->ReadMaterialValues(context, task.material, task.width,
                                                      task.height, task.time);
        state.readback = read ? read.Value() : 0;
        state.error = read ? ErrorCode::None : read.Error();
    }

    state.done.Store<platform::MemoryOrder::Release>(true);
}

LinearColor DecodeValue(const uint8* bytes) noexcept {
    uint16 bits[ValueChannels];
    memcpy(bits, bytes, sizeof(bits));
    return {Float16::FromBits(bits[0]).ToFloat(), Float16::FromBits(bits[1]).ToFloat(),
            Float16::FromBits(bits[2]).ToFloat(), Float16::FromBits(bits[3]).ToFloat()};
}

} // namespace

Result<uint64> LaneUiRenderer::RequestMaterialValues(UiMaterialId material, uint32 width,
                                                     uint32 height) noexcept {
    using RequestResult = Result<uint64>;
    DropCancelledValues();
    if (materials_.Find(material) == nullptr) {
        return RequestResult::Failure(ErrorCode::NotFound);
    }

    if (width == 0 || height == 0 || width > MaxMaterialValueSize ||
        height > MaxMaterialValueSize) {
        return RequestResult::Failure(ErrorCode::InvalidArgument);
    }

    auto state = SharedPtr<detail::UiMaterialReadState>::TryMake(allocator_);
    if (!state) {
        return RequestResult::Failure(state.Error());
    }

    const uint64 id = ++nextValueRequest_;
    if (auto added = valueRequests_.TryPushBack({id, state.Value(), width, height, false});
        !added) {
        return RequestResult::Failure(added.Error());
    }

    detail::UiMaterialReadTask task;
    task.renderer = &laneRenderer_;
    task.state = Move(state.Value());
    task.material = material;
    task.width = width;
    task.height = height;
    task.time = materialTime_;
    if (auto posted = lane_.PostResource(Move(task), &ReadMaterialOnLane); !posted) {
        (void)valueRequests_.TryRemoveAt(valueRequests_.Size() - 1);
        return RequestResult::Failure(posted.Error());
    }

    return RequestResult::Success(id);
}

Result<render::RenderBlob> LaneUiRenderer::TakeValueBlob(const ValueRequest& request) noexcept {
    using BlobResult = Result<render::RenderBlob>;
    const detail::UiMaterialReadState& state = *request.state;
    if (state.done.Load<platform::MemoryOrder::Acquire>()) {
        if (state.error != ErrorCode::None) {
            return BlobResult::Failure(
                state.error == ErrorCode::NotReady ? ErrorCode::DependencyFailed : state.error);
        }

        auto blob = lane_.TakeReadback(state.readback);
        if (blob || blob.Error() != ErrorCode::NotFound) {
            return blob;
        }

        // 실패한 복사는 결과를 남기지 않는다.
        if (!lane_.HasReadback(state.readback)) {
            return BlobResult::Failure(ErrorCode::DependencyFailed);
        }
    }

    // 끝나지 않을 요청을 기다리지 않는다.
    const ErrorCode failure = lane_.Failure();
    return BlobResult::Failure(failure != ErrorCode::None ? failure
                               : lane_.IsDeviceLost()     ? ErrorCode::Destroyed
                                                          : ErrorCode::NotReady);
}

Result<void> LaneUiRenderer::TakeMaterialValues(uint64 request,
                                                Array<LinearColor>& values) noexcept {
    DropCancelledValues();
    for (usize index = 0; index < valueRequests_.Size(); ++index) {
        const ValueRequest& found = valueRequests_[index];
        if (found.id != request || found.cancelled) {
            continue;
        }

        auto blob = TakeValueBlob(found);
        if (!blob && blob.Error() == ErrorCode::NotReady) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        const usize count = static_cast<usize>(found.width) * found.height;
        if (auto removed = valueRequests_.TryRemoveAt(index); !removed) {
            return removed;
        }

        if (!blob) {
            return Result<void>::Failure(blob.Error());
        }

        const Span<const uint8> bytes = blob.Value().View();
        if (bytes.Size() != count * ValuePixelBytes) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        if (auto resized = values.TryResize(count); !resized) {
            return resized;
        }

        for (usize pixel = 0; pixel < count; ++pixel) {
            values[pixel] = DecodeValue(bytes.Data() + pixel * ValuePixelBytes);
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void LaneUiRenderer::CancelMaterialValues(uint64 request) noexcept {
    for (ValueRequest& entry : valueRequests_) {
        if (entry.id == request) {
            entry.cancelled = true;
            entry.state->cancelled.Store<platform::MemoryOrder::Release>(true);
        }
    }

    DropCancelledValues();
}

void LaneUiRenderer::DropCancelledValues() noexcept {
    for (usize index = valueRequests_.Size(); index > 0; --index) {
        const ValueRequest& entry = valueRequests_[index - 1];
        if (!entry.cancelled) {
            continue;
        }

        // 결과를 꺼내야 렌더 lane의 보관함이 빈다.
        if (auto blob = TakeValueBlob(entry); blob || blob.Error() != ErrorCode::NotReady) {
            (void)valueRequests_.TryRemoveAt(index - 1);
        }
    }
}

void LaneUiRenderer::CancelAllValues() noexcept {
    for (ValueRequest& entry : valueRequests_) {
        entry.cancelled = true;
        entry.state->cancelled.Store<platform::MemoryOrder::Release>(true);
    }

    DropCancelledValues();
}

} // namespace rocks::ui
