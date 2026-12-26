#pragma once

#include "TextToolTestSupport.h"

#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/AssetTextGather.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <Object/TypeRegistry.h>

// text-sync·text-check 에셋 행 시험의 가짜 공급이다(Docs/Design/Localization 7.3절 "LZ5c3d1 구현
// 규칙"·"LZ5c3e1 구현 규칙").
namespace rocks::textassetsourcetest {

// 등록부(타입 없음 — 귀속 파일이 없으면 메타데이터 문구는 없다)다. 공급이 있는 text-sync·
// text-check는 등록부가 있어야 한다.
struct FakeAssetRegistry {
    FakeAssetRegistry() : types(allocator) {
    }

    SystemAllocator allocator;
    TypeRegistry types;
};

// 에셋 하나의 문구 자리다.
struct FakeText {
    StringView key;
    StringView source;
    StringView field;
};

// 에셋 하나의 코드 문구(CodeLiteral) 자리다.
struct FakeCode {
    StringView key;
    StringView field;
};

// 가짜 공급의 에셋 하나다. file은 시험 폴더 기준 상대 경로다. failure가 None이 아니면 모으기가 그
// 오류(이유 reason)로 실패한다.
struct FakeAsset {
    StringView mount;
    StringView path;
    StringView id;
    StringView file;
    Span<const FakeText> texts;
    ErrorCode failure = ErrorCode::None;
    StringView reason{};
    Span<const FakeCode> codes{};
};

// 정한 에셋을 열거하고 모으는 가짜 공급이다. 받은 인자(Content 폴더·asset 글자·모은 경로 순)를
// 기록한다.
class FakeAssetSource final : public TextSyncAssetSource {
public:
    // 시험 저장소의 엔진 플러그인이다. 따로 정하지 않으면 프로젝트가 이것만 켰다.
    static constexpr StringView DefaultPluginMounts[] = {"/Zed"};

    FakeAssetSource(const texttooltest::CommandScratch& scratch,
                    Span<const FakeAsset> assets) noexcept
        : contentFolders(TextAllocator()), gathered(TextAllocator()), scratch_(scratch),
          assets_(assets) {
    }

    // `/Engine`·`/Game`이 아닌 마운트(플러그인)는 pluginMounts에 있을 때만 있다.
    Result<bool> HasMount(StringView mount) noexcept override {
        ++mountQueries;
        for (const StringView plugin : pluginMounts) {
            if (plugin == mount) {
                return Result<bool>::Success(true);
            }
        }

        return Result<bool>::Success(false);
    }

    Result<void> ListAssets(StringView mount, StringView contentFolder,
                            Array<TextSyncAssetEntry>& out) noexcept override {
        ++lists;
        String folder(TextAllocator());
        CHECK(folder.TryAssign(contentFolder));
        CHECK(contentFolders.TryPushBack(Move(folder)));
        if (listFailure != ErrorCode::None && mount == listFailureMount) {
            return Result<void>::Failure(listFailure);
        }

        out.Clear();
        for (const FakeAsset& asset : assets_) {
            if (asset.mount != mount) {
                continue;
            }

            TextSyncAssetEntry entry;
            CHECK(entry.path.TryAssign(asset.path));
            auto id = TryParseGuid(asset.id);
            CHECK(id);
            entry.id = id ? id.Value() : Guid{};
            const String file = scratch_.Path(asset.file);
            CHECK(entry.file.TryAssign(file.View()));
            CHECK(out.TryPushBack(Move(entry)));
        }

        return Result<void>::Success();
    }

    Result<void> GatherAsset(const TextSyncAssetEntry& entry, StringView asset,
                             AssetTextGatherResult& out, String& reason) noexcept override {
        String used(TextAllocator());
        CHECK(used.TryAssign(asset));
        CHECK(gathered.TryPushBack(Move(used)));
        out.texts.Clear();
        out.codeTexts.Clear();
        for (const FakeAsset& fake : assets_) {
            if (fake.path != entry.path.View()) {
                continue;
            }

            if (fake.failure != ErrorCode::None) {
                CHECK(reason.TryAssign(fake.reason));
                return Result<void>::Failure(fake.failure);
            }

            for (const FakeText& text : fake.texts) {
                TextSyncText added;
                CHECK(added.key.TryAssign(text.key));
                CHECK(added.source.TryAssign(text.source));
                CHECK(added.asset.TryAssign(wrongAsset ? StringView("/Engine/Other") : asset));
                CHECK(added.field.TryAssign(text.field));
                CHECK(added.file.TryAssign(wrongFile ? StringView("Other.rasset")
                                                     : entry.file.View()));
                CHECK(out.texts.TryPushBack(Move(added)));
            }

            for (const FakeCode& code : fake.codes) {
                AssetCodeTextUse use;
                CHECK(use.key.TryAssign(code.key));
                CHECK(use.field.TryAssign(code.field));
                CHECK(out.codeTexts.TryPushBack(Move(use)));
            }

            return Result<void>::Success();
        }

        CHECK(false);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    usize lists = 0;
    usize mountQueries = 0;
    Span<const StringView> pluginMounts{DefaultPluginMounts};
    // listFailureMount의 열거가 이 오류로 실패한다(None이면 실패하지 않는다).
    ErrorCode listFailure = ErrorCode::None;
    StringView listFailureMount = "/Engine";
    // 문구의 asset·file을 받은 값과 다르게 채운다(공급 계약 위반).
    bool wrongAsset = false;
    bool wrongFile = false;
    Array<String> contentFolders;
    // 모은 순서의 asset 글자다.
    Array<String> gathered;

private:
    const texttooltest::CommandScratch& scratch_;
    Span<const FakeAsset> assets_;
};

} // namespace rocks::textassetsourcetest
