#pragma once

#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetTransport/NetCapture.h>

namespace rocks::net {

// net-report의 여러 보고가 함께 쓰는 쓰기 도구다.

// 줄 안에 넣을 글을 이어 쓰고 첫 오류를 기억한다. 잘린 글을 온전한 것처럼 보이지 않도록, 쓰는 쪽은
// 다 쓴 뒤에 TextReport::Check로 넘긴다.
class ReportText {
public:
    ReportText() noexcept;

    template <class... Args>
    void Add(StringView format, const Args&... args) noexcept {
        Take(text_.TryAppendFormat(format, args...));
    }

    void Append(StringView text) noexcept {
        Take(text_.TryAppend(text));
    }

    void Take(const Result<void>& written) noexcept {
        error_ = written || error_ != ErrorCode::None ? error_ : written.Error();
    }

    StringBuilderBase& Builder() noexcept {
        return text_;
    }

    StringView View() const noexcept {
        return text_.View();
    }

    ErrorCode Error() const noexcept {
        return error_;
    }

private:
    StringBuilder<> text_;
    ErrorCode error_ = ErrorCode::None;
};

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

    // 줄에 넣을 글을 만들다 난 오류도 보고의 오류다.
    void Check(const ReportText& text) noexcept {
        error_ = error_ == ErrorCode::None ? text.Error() : error_;
    }

    Result<void> Finish() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    StringBuilderBase* out_;
    ErrorCode error_ = ErrorCode::None;
};

// 파일이나 상대가 정한 글이다. 줄과 따옴표를 깨는 문자는 바꾼다.
struct PrintableText {
    StringView text;
};

inline PrintableText Printable(StringView text) noexcept {
    return PrintableText{text};
}

// 낼 수 없으면 "-"인 수다.
struct OptionalNumber {
    bool has = false;
    double value = 0.0;
};

double PercentOf(uint64 part, uint64 whole) noexcept;
double RelativeSeconds(uint64 timeNs, uint64 originNs) noexcept;
const char* DirectionName(NetCaptureDirection direction) noexcept;

// JsonWriter는 첫 오류를 기억하므로 Finish만 본다.
void Field(JsonWriter& json, StringView key, uint64 value) noexcept;
void Field(JsonWriter& json, StringView key, double value) noexcept;
void Field(JsonWriter& json, StringView key, StringView value) noexcept;
void BoolField(JsonWriter& json, StringView key, bool value) noexcept;

} // namespace rocks::net

namespace rocks {

template <>
struct Formatter<net::PrintableText> {
    static Result<void> Format(StringBuilderBase& out, const net::PrintableText& value,
                               StringView spec) noexcept;
};

template <>
struct Formatter<net::OptionalNumber> {
    static Result<void> Format(StringBuilderBase& out, const net::OptionalNumber& value,
                               StringView spec) noexcept;
};

} // namespace rocks
