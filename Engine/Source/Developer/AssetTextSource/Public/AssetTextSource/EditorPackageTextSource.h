#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>

// 에디터 패키지 집합으로 에셋 문구를 모으는 text-sync 에셋 공급이다(Docs/Design/Localization 7.3절
// "LZ5c3d2d 구현 규칙" d2d3). 마운트의 에셋을 색인으로 열거하고, 에셋 하나를 열어 패키지 그래프
// (GatherAssetTexts)·레벨·Prefab 본문(GatherWorldBodyTexts)·override 집합(GatherPrefabOverrideTexts
// — 레벨 배치, prefab variant·중첩)의 문구를 모은 뒤 그 호출에서 연 패키지를 닫는다. 파일에 저장된
// 값만 모으고 편집 World를 펼치지 않는다.
//
// 사용 예(Strata 명령 모드 — 세션이 이것을 만든다):
//   EditorPackageTextSource source(types, names, layout, service, nullptr);
//   TextSyncCommandContext context{&types, &source};
//   auto ran = RunTextSyncCommand(&context, args, output);
//
// 수명: 넘긴 것은 모두 빌린다(공급보다 오래 산다). 공급은 prefab 원형 캐시를 쥐므로(원형 lease가
// types를 가리킨다) types를 닫기 전에 버린다. 스레드: 서비스 집합의 소유 스레드 전용이다.
namespace rocks {

class AssetService;
class AssetTypeHookTable;
class LevelScriptRegistryBinder;
class NamePool;
class ProjectLayout;
class TypeRegistry;

class ROCKS_ASSETTEXTSOURCE_API EditorPackageTextSource final : public TextSyncAssetSource {
public:
    // types — 에셋·본문 타입 등록부(서비스 집합의 것). names — 서비스 집합의
    // registryOptions.names와 같은 이름 풀(원형·임시 Registry의 이름 풀). layout — 서비스를 만든
    // 배치(공급의 마운트). service — Initialize 끝난 서비스(집합은 hooks 없이 연 것이어야 한다 —
    // 원본 재구성 hook이 값을 바꾸지 않게). hooks — 레벨 Sparks binder를 찾을 테이블(null 가능 —
    // 없으면 Sparks 클래스 Actor를 담은 레벨은 모르는 형 NotFound로 그 에셋이 실패한다).
    EditorPackageTextSource(TypeRegistry& types, NamePool& names, const ProjectLayout& layout,
                            AssetService& service, const AssetTypeHookTable* hooks) noexcept;
    ~EditorPackageTextSource();

    EditorPackageTextSource(const EditorPackageTextSource&) = delete;
    EditorPackageTextSource& operator=(const EditorPackageTextSource&) = delete;

    // 배치에 mount(`/Fishing` — 대소문자 무시)가 있는지다. 오류: 할당 실패.
    Result<bool> HasMount(StringView mount) noexcept override;

    // mount의 색인 항목을 out에 둔다(path, id, `<Content 폴더>/<fileName>`). 실패면 out은 빈다.
    // 오류: 배치에 그 마운트가 없거나 그 Content 폴더가
    // contentFolder와 다름 WrongContext, 색인에 그 마운트(진단 상대 포함)의 읽지 못한
    // 패키지(Warning 아닌 진단)나 같은 id·같은 경로 항목이 있음 CorruptData(그 진단마다 Error 로그
    // — 빠진 에셋의 번역을 지우지 않게), 열거·할당 실패는 그 오류.
    Result<void> ListAssets(StringView mount, StringView contentFolder,
                            Array<TextSyncAssetEntry>& out) noexcept override;

    // entry를 열어 모은다(out을 비우고 채운다 — 실패면 out은 빈다). 성공·실패 모두 이 호출에서 연
    // 패키지를 닫는다.
    // 오류(reason은 영어 단계 이름 — "open"·"package texts"·"representative asset"·"level body"·
    // "prefab body"·"level placement"·"prefab variant"·"prefab nested instance"·"close". override
    // 집합 단계면 뒤에 ` <site> (prefab <AssetId>)`나 ` <site> (no prefab)`. 오류 이름은 넣지
    // 않는다): 열기·대표 에셋 오류, 본문 읽기·풀기 오류(본문 없이 테이블만 있음·빈 배치 원소·크기
    // 초과 CorruptData 등), 배치·중첩·variant 기준 참조가 빔 CorruptData, 원형 풀기의 오류(없는
    // prefab NotFound 등), 모으기의 오류, 닫기 오류(모으기도 실패했으면 모으기 오류를 돌려주고 닫기
    // 오류는 Error 로그), 할당 실패.
    //
    // 사용 예:
    //   String reason(allocator);
    //   if (auto got = source.GatherAsset(entry, "/Game/Maps/Town 7302", out, reason); !got) {
    //       // got.Error()와 reason("level placement 7e9a...-... (prefab 7301)")을 보고한다.
    //   }
    Result<void> GatherAsset(const TextSyncAssetEntry& entry, StringView asset,
                             AssetTextGatherResult& out, String& reason) noexcept override;

private:
    TypeRegistry* types_ = nullptr;
    NamePool* names_ = nullptr;
    const ProjectLayout* layout_ = nullptr;
    AssetService* service_ = nullptr;
    const LevelScriptRegistryBinder* binder_ = nullptr;
    PrefabArchetypeCache cache_;
    PrefabEditorArchetypes archetypes_;
};

} // namespace rocks
