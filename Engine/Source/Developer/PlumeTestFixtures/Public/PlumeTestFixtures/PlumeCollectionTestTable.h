#pragma once

#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <PlumeCompiler/PlumeCollectionResolver.h>
#include <PlumeCompiler/PlumeResolvedCollection.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>

// 시험 컬렉션 찾기다(Docs/Design/Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md
// 12.11.12절 — PlumeScriptCallTestEnv의 스크립트 표처럼 문서 표). namespace 줄마다 찾음(asset·
// namespace 이름·선언) 또는 오류 답을 둔다. 표에 없는 namespace는 NotFound다. 비교는 ASCII 대소문자
// 무시다(12.11.4절).
//
// 사용 예:
//   CollectionTestTable table;
//   const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float}};
//   table.Add("wind", CollectionTestAsset(1), env.Intern("Wind"), wind);
//   table.Fail("twin", ErrorCode::AlreadyExists);
//   system.collections = &table;
//
// 수명: 표의 글·선언은 시험이 쥔다(찾기보다 오래 산다).
namespace rocks::plume_compiler_test {

inline constexpr usize CollectionTestMaxRows = 8;

// 시험 컬렉션 asset id다.
inline constexpr AssetId CollectionTestAsset(uint64 low) noexcept {
    return AssetId{Guid{0xC011EC7100000000ull, low}};
}

class CollectionTestTable final : public PlumeCollectionResolver {
public:
    void Add(StringView space, AssetId asset, Name collectionNamespace,
             Span<const PlumeUserParameterDecl> parameters) noexcept {
        Need(count_ < CollectionTestMaxRows, "collection test table is full");
        rows_[count_++] = Row{space, ErrorCode::None,
                              PlumeResolvedCollection{asset, collectionNamespace, parameters}};
    }

    void Fail(StringView space, ErrorCode error) noexcept {
        Need(count_ < CollectionTestMaxRows, "collection test table is full");
        rows_[count_++] = Row{space, error, PlumeResolvedCollection{}};
    }

    Result<PlumeResolvedCollection>
    ResolveCollection(StringView collectionNamespace) const noexcept override {
        ++calls;
        for (usize index = 0; index < count_; ++index) {
            const Row& row = rows_[index];
            if (!EqualsIgnoringAsciiCase(row.space, collectionNamespace)) {
                continue;
            }

            return row.error == ErrorCode::None
                       ? Result<PlumeResolvedCollection>::Success(row.found)
                       : Result<PlumeResolvedCollection>::Failure(row.error);
        }

        return Result<PlumeResolvedCollection>::Failure(ErrorCode::NotFound);
    }

    // 찾기를 부른 수다.
    mutable usize calls = 0;

private:
    struct Row {
        StringView space;
        ErrorCode error = ErrorCode::None;
        PlumeResolvedCollection found;
    };

    Row rows_[CollectionTestMaxRows];
    usize count_ = 0;
};

} // namespace rocks::plume_compiler_test
