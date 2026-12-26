#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>

namespace rocks::editor {

// 화면에서 고른 문구를 받는 확장이다(Docs/Design/Localization 7.10절 "LZ18c 구현 규칙" — UE
// Translation Picker). 셸의 어느 창에서든 문구 위에 마우스를 두고 Ctrl+Alt+Shift+K를 누르면 부른다
// (개발 빌드). 번역 패널 모듈이 하나 등록한다.
//
// - owner: 등록한 쪽 이름이다(등록을 놓을 때까지 산다 — 모듈 상수).
// - pick: 고른 문구와 그 문구를 보인 문맥이다. 번역 대상 부분이 하나 이상 있는 문구만 온다. 인자는
//   부르는 동안만 유효하므로 나중에 쓰려면 Text는 Clone하고 문맥은 복사한다. 패널을 열어도 된다. 이
//   안에서 등록하거나 토큰을 놓지 않는다.
// - lease: 등록한 모듈의 코드 lease다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = shell->Extensions().RegisterTextPicker(
//       {.owner = "TranslationEditor",
//        .pick = Delegate<void(const Text&, const TextContextSnapshot&)>::CreateRaw(
//            this, &Module::RevealText),
//        .lease = context.Lease()});
struct TextPickerExtension {
    StringView owner{};
    Delegate<void(const Text&, const TextContextSnapshot&)> pick{};
    ModuleLease lease{};
};

} // namespace rocks::editor
