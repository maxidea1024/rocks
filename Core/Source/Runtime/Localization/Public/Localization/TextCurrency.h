#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureRules.h>

namespace rocks {

// 통화가 붙은 금액이다(Docs/Design/Localization 5.8절). 서식 자리 {Price, number, currency}에
// 넘기면 보는 사람의 언어로 쓰지만 통화는 바뀌지 않는다: 10.99달러는 en "$10.99", de "10,99 $"다.
// 환율은 다루지 않는다.
//
// 상점 가격처럼 정확해야 하는 값은 TryFromMinorUnits(가장 작은 단위의 정수)로 만든다. 실수 금액은
// TryFromAmount다. 값이라 복사가 싸고 할당하지 않는다. 기본값은 통화 없음(ISO 4217 "XXX") 0이다.
//
// 사용 예:
//   auto price = TextCurrency::TryFromMinorUnits(1099, 2, "USD");
//   Text label = Loc("Shop.Price", "{Price, number, currency}").Format({{"Price", price.Value()}});
class TextCurrency {
public:
    // 통화 코드(ISO 4217)의 글자 수다.
    static constexpr usize CodeBytes = 3;

    constexpr TextCurrency() noexcept = default;

    // 실수 금액이다. 보일 때 그 통화의 소수 자리로 반올림한다. 예: TryFromAmount(9.5, "EUR").
    // 오류: code가 ASCII 대문자 셋이 아니면 InvalidArgument(모르는 통화는 오류가 아니다 — 코드
    // 그대로 보인다).
    static Result<TextCurrency> TryFromAmount(double amount, StringView code) noexcept {
        TextCurrency made;
        if (!made.SetCode(code)) {
            return Result<TextCurrency>::Failure(ErrorCode::InvalidArgument);
        }

        made.amount_ = amount;
        return Result<TextCurrency>::Success(made);
    }

    // 가장 작은 단위의 정수 금액이다. 통화 1이 10^unitDigits 단위다: 10.99달러는 (1099, 2, "USD"),
    // 500원은 (500, 0, "KRW"). 끝까지 정수로 계산한다. unitDigits는 값을 준 쪽(상점 API)의
    // 규칙이고, 보이는 소수 자리는 통화가 따로 정한다. 오류: code가 ASCII 대문자 셋이 아니거나
    // unitDigits가 MaxTextNumberFractionDigits를 넘으면 InvalidArgument.
    static Result<TextCurrency> TryFromMinorUnits(int64 units, uint8 unitDigits,
                                                  StringView code) noexcept {
        TextCurrency made;
        if (unitDigits > MaxTextNumberFractionDigits || !made.SetCode(code)) {
            return Result<TextCurrency>::Failure(ErrorCode::InvalidArgument);
        }

        made.units_ = units;
        made.unitDigits_ = unitDigits;
        made.minorUnits_ = true;
        return Result<TextCurrency>::Success(made);
    }

    // 통화 코드다. 이 값을 빌린다(값이 살아 있는 동안 유효).
    constexpr StringView Code() const noexcept {
        return StringView(code_, CodeBytes);
    }

    // TryFromMinorUnits로 만들었는지다. 참이면 MinorUnits·UnitDigits를, 거짓이면 Amount를 읽는다.
    constexpr bool IsMinorUnits() const noexcept {
        return minorUnits_;
    }

    constexpr double Amount() const noexcept {
        return amount_;
    }

    constexpr int64 MinorUnits() const noexcept {
        return units_;
    }

    constexpr uint8 UnitDigits() const noexcept {
        return unitDigits_;
    }

private:
    constexpr bool SetCode(StringView code) noexcept {
        if (code.ByteCount() != CodeBytes) {
            return false;
        }

        for (usize index = 0; index < CodeBytes; ++index) {
            const char letter = code.Data()[index];
            if (letter < 'A' || letter > 'Z') {
                return false;
            }

            code_[index] = letter;
        }

        return true;
    }

    double amount_ = 0.0;
    int64 units_ = 0;
    char code_[CodeBytes] = {'X', 'X', 'X'};
    uint8 unitDigits_ = 0;
    bool minorUnits_ = false;
};

} // namespace rocks
