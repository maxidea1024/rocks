#pragma once

#include <Core/Error.h>

#include <embree4/rtcore.h>

namespace rocks::ignis {

// 이 스레드에서 난 Embree 오류를 읽고 지운다. 오류는 스레드마다 따로 남으므로 Embree 함수를 부른
// 스레드에서 읽는다. device가 nullptr이면 장치를 열다가 난 오류다.
inline ErrorCode TakeEmbreeError(RTCDevice device) noexcept {
    switch (rtcGetDeviceError(device)) {
    case RTC_ERROR_NONE:
        return ErrorCode::None;
    case RTC_ERROR_OUT_OF_MEMORY:
        return ErrorCode::OutOfMemory;
    case RTC_ERROR_CANCELLED:
        return ErrorCode::Cancelled;
    case RTC_ERROR_UNSUPPORTED_CPU:
        return ErrorCode::UnsupportedCapability;
    default:
        return ErrorCode::DependencyFailed;
    }
}

// Embree 함수가 객체를 주지 않았을 때의 오류다. 오류가 남지 않았어도 성공으로 보지 않는다.
inline ErrorCode TakeEmbreeFailure(RTCDevice device) noexcept {
    const ErrorCode error = TakeEmbreeError(device);
    return error == ErrorCode::None ? ErrorCode::DependencyFailed : error;
}

} // namespace rocks::ignis
