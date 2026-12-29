#include "UsesTextureMips.h"

#include "CustomCodeReader.h"

namespace rocks::material::detail {

namespace {

struct FilteredSample {
    StringView method;
    usize arguments;
};

// 상주한 mip 안에서 장치가 mip을 고르는 표본이다.
constexpr FilteredSample FilteredSamples[] = {{"Sample", 2}, {"SampleBias", 3}, {"SampleGrad", 4}};

// 여는 괄호 다음부터 짝이 되는 닫는 괄호까지의 인자 수다. 닫히지 않으면 0이다.
usize CountArguments(CustomCodeReader reader) noexcept {
    usize arguments = 1;
    usize depth = 1;
    for (CustomCodeToken token = reader.Next(); token.kind != CustomCodeTokenKind::End;
         token = reader.Next()) {
        if (token.IsSymbol('(') || token.IsSymbol('[') || token.IsSymbol('{')) {
            ++depth;
        } else if (token.IsSymbol(')') || token.IsSymbol(']') || token.IsSymbol('}')) {
            --depth;
        } else if (depth == 1 && token.IsSymbol(',')) {
            ++arguments;
        }

        if (depth == 0) {
            return arguments;
        }
    }

    return 0;
}

// reader가 텍스처 이름 바로 뒤에 있을 때, 이어지는 것이 괜찮은 표본인가다. reader는 옮기지 않는다
// (인자 안에도 텍스처 이름이 있을 수 있다).
bool IsFilteredSample(CustomCodeReader reader) noexcept {
    if (!reader.Next().IsSymbol('.')) {
        return false;
    }

    const CustomCodeToken method = reader.Next();
    if (!reader.Next().IsSymbol('(')) {
        return false;
    }

    for (const FilteredSample& sample : FilteredSamples) {
        if (method.IsWord(sample.method)) {
            return CountArguments(reader) == sample.arguments;
        }
    }

    return false;
}

} // namespace

bool UsesTextureMips(StringView code, StringView name) noexcept {
    CustomCodeReader reader(code);
    for (CustomCodeToken token = reader.Next(); token.kind != CustomCodeTokenKind::End;
         token = reader.Next()) {
        if (token.IsWord(name) && !IsFilteredSample(reader)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::material::detail
