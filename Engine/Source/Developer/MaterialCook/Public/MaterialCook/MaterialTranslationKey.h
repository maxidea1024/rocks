#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialTranslationKeyDesc.h>

// 머티리얼 번역 너겟 키다(Docs/Design/MaterialSystem 12.2절 테이블·12.8절 MS3c "번역 너겟").
// AssetId 없는 평평한 키다(static 변형 공유 — 8.5절, 16절 MAS6). 순서: 공통 헤더(정체성·결정적 수학
// 버전·툴체인 지문), 키 배치 버전, 에셋 TypeId, 루트 그래프 semantic hash(파라미터 기본값·기본
// 텍스처 제외), 기본 속성(리플렉션 정규 인코딩), static 값(parameterId 순), 번역 대상 바이트 전체,
// custom 속성 테이블 서명(null이면 "builtin", 아니면 등록 정의를 id 순으로), 쓰인 노드 종류의
// (이름, schemaVersion, loweringVersion) 이름 순 목록(루트와 모은 그래프 전부), 계약
// 버전(MaterialCommon·상수 프로그램·특성 정규 바이트), 의존 (역할 문자열, AssetId, 내용 키)
// 목록((역할, AssetId) 순 — 열지 못한 대상은 None, 텍스처 역할은 아래 위치 목록이 대신한다), 텍스처
// 참조 위치 (그래프 asset(루트는 null), 노드 id, 필드, AssetId(파라미터 기본값 필드면 None), 사실
// 바이트 또는 None) 목록(파라미터 기본 텍스처를 사실이 같은 텍스처로 바꾸면 적중).
//
// 사용 예:
//   auto key = ComputeMaterialTranslationKey(desc);
//   NuggetCacheGet get{MaterialTranslationBucket, key.Value()};
namespace rocks {

// 번역 너겟 정체성이다(IR·생성 규칙·값 배치가 바뀌면 버전 Guid를 바꾼다 — 모든 키가 바뀐다). 버전은
// 머티리얼 쿠킹 설정 키에도 들어가 이미 쿠킹한 패키지가 재사용되지 않게 한다(12.8절).
// 0c: 입자 문맥(168–171)과 기울기 판(7.9절)이 들어간 생성 원문.
// 0d: 결과에 이어진 TexCoord만 세는 맞춤 UV(6장, 개정 178)와 custom 출력 module 배치(IR 판 11).
// 0e·0f: 색 투과와 closure의 specular profile(LayeredSurface 10장·12.3절).
// 10: 위 둘(0d와 0f)을 합친 생성 원문.
// 11: Displacement 진입점(Docs/Design/Polyte 9장).
// 12: 런타임 가상 텍스처를 읽는 노드와 텍스처 slot의 내용 종류(VirtualTexture 7.6절).
// 13: 아래 14에서 위 12가 빠진 것(합치기 전 스트리밍 쪽의 번호).
// 14: 텍스처를 읽는 배율(part 6 — Docs/Design/TextureStreaming 5.7.6절), 상주 mip에 맞춘 절대 mip
// 표본과 전체 상주 표시(5.8.1절).
// 15: 물리 재질 출력의 재질(part 15 — 21.5절).
inline constexpr NuggetProcessorId MaterialTranslationNuggetId{
    Guid{0x524f434b4d415452ull, 0x0000000000000001ull},
    Guid{0x524f434b4d41544eull, 0x0000000000000015ull}};

// 번역 너겟 bucket이다(소문자 규칙 — UE "MaterialTranslation" 버킷 대응, 12.1절).
inline constexpr char MaterialTranslationBucket[] = "material_translation";

// 키 본문 배치 버전이다(배치가 바뀌면 올린다).
inline constexpr uint32 MaterialTranslationKeyLayoutVersion = 14;

// 생성 원문이 기대는 MaterialCommon.rsh 계약 버전이다(그 계약이 바뀌면 올린다 — 7.2절).
inline constexpr uint32 MaterialCommonContractVersion = 2;

// 번역 대상의 키 byte다(번역 너겟 키와 처리기 설정 키의 형식 사실이 함께 쓴다 — 12.8절 MS3d3 리뷰
// 반영: 대상 유도가 다른 칸을 읽게 되면 두 키가 함께 따른다).
ROCKS_MATERIALCOOK_API void
WriteMaterialTranslationTarget(NuggetKeyWriter& writer,
                               const material::MaterialTranslationTarget& target) noexcept;

// custom 속성 테이블 서명을 쓴다(null이면 "builtin", 아니면 등록 정의를 id 순으로 — 번역 키와
// 처리기 설정 키가 함께 쓴다, 12.8절). 오류: 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
WriteMaterialAttributeSignature(NuggetKeyWriter& writer,
                                const material::MaterialAttributeTable* table) noexcept;

// 노드 종류 하나의 서명이다: 종류 이름, 서술 버전, lowering 버전이고, 모듈이 등록한 사용자 출력
// 노드면 출력 정의도 쓴다(출력 정의만 바뀌어도 옛 결과를 쓰지 않는다 — 지형 14.6.1절). 번역 키와
// 처리기 설정 키가 함께 쓴다.
ROCKS_MATERIALCOOK_API void
WriteMaterialNodeSignature(NuggetKeyWriter& writer, const material::MaterialNodeSnapshot& nodes,
                           const material::MaterialNodeDefinition& definition) noexcept;

// desc의 번역 너겟 키다. 오류: desc의 필수 포인터가 null이거나 카탈로그와 Registry의 NamePool이
// 다르거나 static 값의 parameterId가 겹치면 InvalidArgument, semantic hash 오류,
// 리플렉션 쓰기 오류, 할당 실패.
ROCKS_MATERIALCOOK_API Result<ContentHash>
ComputeMaterialTranslationKey(const MaterialTranslationKeyDesc& desc) noexcept;

} // namespace rocks
