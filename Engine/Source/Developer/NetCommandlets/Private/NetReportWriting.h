#pragma once

#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetTransport/NetCapture.h>

namespace rocks::net {

// net-report의 여러 보고가 함께 쓰는 쓰기 도구다.

// 여러 줄을 이어 쓰고 첫 오류를 기억한다.
class TextReport {
public:
    explicit TextReport(StringBuilderBase& out) noexcept : out_(&out) {
    }

    template <class... Args>
    void Line(StringView format, const Args&... args) noexcept {
        if (error_ != ErrorCode::None) {
            return;
        }

        if (auto written = out_->TryAppendFormat(format, args...); !written) {
            error_ = written.Error();
        } else if (auto ended = out_->TryAppend("\n"); !ended) {
            error_ = ended.Error();
        }
    }

    Result<void> Finish() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    StringBuilderBase* out_;
    ErrorCode error_ = ErrorCode::None;
};

// 파일이나 상대가 정한 글이다. 줄과 따옴표를 깨는 문자는 바꾼다.
void AppendPrintable(StringBuilderBase& out, StringView text) noexcept;
String Printable(StringView text) noexcept;

double PercentOf(uint64 part, uint64 whole) noexcept;
double RelativeSeconds(uint64 timeNs, uint64 originNs) noexcept;
const char* DirectionName(NetCaptureDirection direction) noexcept;

// JsonWriter는 첫 오류를 기억하므로 Finish만 본다.
void Field(JsonWriter& json, StringView key, uint64 value) noexcept;
void Field(JsonWriter& json, StringView key, double value) noexcept;
void Field(JsonWriter& json, StringView key, StringView value) noexcept;
void BoolField(JsonWriter& json, StringView key, bool value) noexcept;

} // namespace rocks::net
