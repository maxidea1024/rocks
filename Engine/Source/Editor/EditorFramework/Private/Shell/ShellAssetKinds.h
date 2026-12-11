#pragma once

#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// 셸 기본 종류 표의 한 줄이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD148): 편집기 모듈이
// 아직 없는 엔진 에셋 형식의 도구 이름 → 표시 이름·아이콘·색·범주다.
struct ShellAssetKindRow {
    StringView toolName;
    TextLiteral displayName;
    ui::VectorImageKey icon;
    ui::ThemeSlot tint;
    AssetCategory category;
};

// 셸 기본 종류 표다(시험이 TypeRegistry와 맞는지 본다). LevelAsset은 ShellLevels가 등록한다.
Span<const ShellAssetKindRow> ShellAssetKindRows() noexcept;

// 셸 기본 종류 등록이다(33장 STD148). 셸 타입 세션을 연 뒤 Register가 표의 형식마다 종류를
// 등록하고 토큰을 쥔다. 편집기 모듈(ST12)이 생기면 그 형식은 표에서 빼고 그 모듈이 등록한다. UI
// 스레드 전용이다.
//
// 수명: 등록부보다 먼저 끝난다(소멸이 토큰을 놓는다).
class ShellAssetKinds {
public:
    explicit ShellAssetKinds(Allocator& allocator) noexcept;

    ShellAssetKinds(const ShellAssetKinds&) = delete;
    ShellAssetKinds& operator=(const ShellAssetKinds&) = delete;

    // 표의 형식을 kinds에 등록한다. types에 없는 도구 이름(그 형식 모듈이 셸 타입 세션에 없음 —
    // AssetTypeModules)은 빠지고 빠진 이름을 Info 한 줄로 남긴다(그 형식의 에셋은 색인에서도
    // Unknown이다). 그 밖의 조회 실패는 Warning 뒤 그 형식만 빠진다. 오류: 두 번 부름
    // AlreadyExists, 등록부 오류(같은 타입이 이미 있음 AlreadyExists — 표와 편집기 모듈이 겹침),
    // 할당 실패(실패하면 등록한 것을 모두 놓는다).
    Result<void> Register(AssetKindRegistry& kinds, TypeRegistry& types) noexcept;

    // 등록한 종류 수다.
    usize Count() const noexcept {
        return tokens_.Size();
    }

    // 등록을 모두 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    Allocator& allocator_;
    Array<AssetKindToken> tokens_;
    bool registered_ = false;
};

} // namespace rocks::editor
