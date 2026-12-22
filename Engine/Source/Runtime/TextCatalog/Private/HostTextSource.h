#pragma once

// 호스트가 쿠킹한 문구와 번역 파일 가운데 무엇을 읽을지 고르는 규칙이다(Docs/Design/Localization
// 7.6절 "LZ5b2c 구현 규칙" 호스트). 출시 빌드 규칙을 개발 빌드 시험에서도 볼 수 있게 값으로 받는다.
namespace rocks::textcatalog {

// ReadsCookedTexts의 입력이다.
struct HostTextSourceInput {
    // 출시 빌드(IsReleaseBuild)인지다.
    bool release = false;
    // 호스트가 쿠킹 루트를 줬는지다.
    bool hasCookedRoot = false;
    // 그 쿠킹 루트가 사용자가 정한 값(`asset.cooked_root`)인지다.
    bool configured = false;
    // 쿠킹한 원문 catalog(`Localization/en.textcat`)가 있는지다.
    bool hasCookedSource = false;
    // 엔진 디렉터리에 번역 파일 폴더(`Content/Localization`)가 있는지다.
    bool hasEngineTexts = false;
};

// 쿠킹한 문구를 읽을지다(거짓이면 번역 파일).
constexpr bool ReadsCookedTexts(const HostTextSourceInput& input) noexcept {
    if (!input.hasCookedRoot) {
        return false;
    }

    // 출시 빌드는 쿠킹한 문구만 읽는다(없으면 원문이 보인다 — 번역 파일로 대신하지 않는다).
    if (input.release) {
        return true;
    }

    return input.hasCookedSource && (input.configured || !input.hasEngineTexts);
}

} // namespace rocks::textcatalog
