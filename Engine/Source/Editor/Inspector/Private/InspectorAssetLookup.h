#pragma once

#include <Object/AssetId.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorAssetContext.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>

namespace rocks {

class TypeRegistry;
struct FieldEditorMeta;

} // namespace rocks

// 에셋 참조 칸의 에셋 문맥 함수다(Docs/Design/RocksStrata 29장 ST6d 세부 7 ST6d5 — 필드 행 에셋
// 칸과 공개 에셋 칸 InspectorObjectEntryBox가 같이 쓴다). 함수는 문맥의 에셋 세션이 열려 있다고
// 본다 (호출자가 AssetLookupOpen으로 먼저 본다). UI 스레드 전용이다.
namespace rocks::editor {

// 에셋 칸 하나의 고르기 조건이다(호출 동안만 빌린다). expected는 기대 형식 조회 결과다(빈 lease면
// 모두). 조회 오류는 함수마다 필드 행의 옛 검사 순서 자리에서 돌려준다(아래 함수 주석). meta는 필드
// 필터(AllowedTypes 등 — 공개 에셋 칸은 null), name은 Warning 로그의 칸 이름이다.
struct InspectorAssetTarget {
    const InspectorAssetContext& context;
    TypeRegistry& types;
    const FieldEditorMeta* meta = nullptr;
    const Result<TypeLease>& expected;
    StringView name{};
    Allocator& allocator;
    // 형식이 맞는 에셋을 더 좁히는 조건이다(비면 모두).
    Delegate<bool(AssetId)> accepts{};
};

// 에셋 대표 타입이 참조 칸에 맞는지 판정한다(타입마다 한 번 조회해 기억한다 — 색인은 같은 타입
// 에셋이 많다).
class InspectorAssetTypeGate {
public:
    InspectorAssetTypeGate(TypeRegistry& types, const FieldEditorMeta* meta,
                           const TypeLease& expected, Allocator& allocator) noexcept;

    // type 에셋을 고를 수 있으면 참이다. 형 등록부에 없는 형(이 편집기가 모르는 에셋)은 거짓이다.
    // 오류: 형 조회 오류(없음 말고), 할당 실패.
    Result<bool> Accepts(TypeId type) noexcept;

private:
    struct Verdict {
        TypeId type{};
        bool accepted = false;
    };

    TypeRegistry& types_;
    const FieldEditorMeta* meta_ = nullptr;
    const TypeLease& expected_;
    Array<Verdict> verdicts_;
};

// 문맥의 에셋 세션이 열려 있는지다(아니면 에셋 칸 함수가 NotReady).
bool AssetLookupOpen(const InspectorAssetContext& context) noexcept;

// 논리 경로의 마지막 구성 요소다(UE 에셋 고르기 목록의 에셋 이름).
StringView AssetLeafName(StringView path) noexcept;

// asset이 target에 맞는지다(색인에 없으면 거짓, 같은 id가 둘인 항목은 거짓). 오류: 기대 형식
// 조회 오류(맨 먼저), 색인 조회 오류(없음 말고), 형 조회 오류.
Result<bool> AcceptsAssetFor(const InspectorAssetTarget& target, AssetId asset) noexcept;

// object가 든 패키지의 에셋이다(null이면 빈 id). representative는 object가 그 에셋의 대표
// 객체인지다. 오류: 패키지 없음(편집 패키지 집합 밖) NotFound, Registry 오류.
Result<AssetId> PackageAssetOf(const InspectorAssetContext& context, ObjectHandle object,
                               bool& representative) noexcept;

// asset을 열어 대표 객체 handle을 준다(열기 전에 형을 본다 — 맞지 않으면 TypeMismatch, 열기 경고는
// Warning 로그). 오류: 색인에 없음, 기대 형식 조회 오류(색인 다음), 형 조회·열기 오류.
Result<ObjectHandle> OpenAssetRepresentative(const InspectorAssetTarget& target,
                                             AssetId asset) noexcept;

// Asset Browser 선택에서 target에 맞는 첫 에셋이다(사라졌거나 id가 겹친 에셋은 건너뜀). 오류:
// 브라우저 연결 없음 NotReady, 기대 형식 조회 오류, 맞는 것 없음 NotFound, 선택·형 조회 오류.
Result<AssetId> SelectedAssetFor(const InspectorAssetTarget& target) noexcept;

// asset의 표시 이름(논리 경로 마지막 구성 요소)을 out 끝에 더한다. 오류: 색인에 없음, 할당 실패.
Result<void> AppendAssetDisplayName(const InspectorAssetContext& context, AssetId asset,
                                    String& out) noexcept;

// asset의 논리 경로 전체를 out 끝에 더한다(예 "/Game/Kit/Wheel"). 오류: 색인에 없음, 할당 실패.
Result<void> AppendAssetPath(const InspectorAssetContext& context, AssetId asset,
                             String& out) noexcept;

// asset의 참조 글(Asset Browser Copy Reference와 같은 "Type'/Path'")을 out 끝에 더한다. 오류:
// 색인에 없음, 형 조회 오류, 할당 실패.
Result<void> AppendAssetReferenceText(const InspectorAssetContext& context, TypeRegistry& types,
                                      AssetId asset, String& out) noexcept;

// 참조 글 text를 target에 맞는 에셋으로 푼다. 오류: 글 형식 InvalidArgument, 색인에 없음, 기대
// 형식 조회 오류, 맞지 않음 TypeMismatch.
Result<AssetId> ParseAssetFor(const InspectorAssetTarget& target, StringView text) noexcept;

// asset을 여는 에셋 편집기가 있는지다(종류 등록부가 없으면 거짓).
bool CanOpenAssetEditor(const InspectorAssetContext& context, AssetId asset) noexcept;

// asset의 에셋 편집기를 연다. 오류: 종류 등록부 없음 NotReady, 색인에 없음, 열기 오류.
Result<void> OpenAssetEditor(const InspectorAssetContext& context, AssetId asset) noexcept;

// Asset Browser에서 asset을 보인다. 오류: 브라우저 연결 없음 NotReady, 보이기 오류.
Result<void> ShowAssetInBrowser(const InspectorAssetContext& context, AssetId asset) noexcept;

} // namespace rocks::editor
