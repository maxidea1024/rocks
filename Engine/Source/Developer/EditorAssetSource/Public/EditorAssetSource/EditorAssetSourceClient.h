#pragma once

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/AssetPackagePreparer.h>
#include <EditorAssetSource/EditorAssetSource.h>

// 에디터 원천의 준비자 client다(Docs/Design/AssetSystem 22.4절 5 "client"·"AS5d2 세부").
// AssetManager 하나가 하나를 쓴다(EditorAssetSource::CreateClient). Begin은 에셋 하나의 준비
// handle을 주고, 원천 Tick이 그 기록을 쿠킹한다. 넘기기(Pump)와 AssetPackagePreparer 구현은 AS5d3이
// 더한다 — 그 전까지 쿠킹이 끝난 기록의 handle은 넘기기 전이라 Pending이다.
//
// 사용 예:
//   auto client = source.CreateClient();
//   auto handle = client.Value()->Begin(asset, LoadPriority::Normal);
//   source.Tick();
//   AssetPrepareStatus status = client.Value()->Status(handle.Value());
//   client.Value()->Release(handle.Value());
//
// 스레드: 원천을 Initialize한 스레드에서만 부른다(Result 함수는 WrongThread, Status·Release는
// platform::Fatal). handle은 Begin을 준 client에만 넘긴다(아니면 platform::Fatal).
namespace rocks {

class ROCKS_EDITORASSETSOURCE_API EditorAssetSourceClient final {
public:
    // 생성 열쇠다. EditorAssetSource만 만들 수 있다 — client는 CreateClient로만 생긴다(원천의
    // client 목록·Describe 수와 어긋나지 않게).
    class CreationKey {
        friend class EditorAssetSource;
        CreationKey() noexcept = default;
    };

    EditorAssetSourceClient(CreationKey key, EditorAssetSource::Impl& source) noexcept;
    EditorAssetSourceClient(const EditorAssetSourceClient&) = delete;
    EditorAssetSourceClient& operator=(const EditorAssetSourceClient&) = delete;

    // asset을 준비한다. 아직 쿠킹하지 않은 기록 중 그 폐포(Begin 때 셸 색인의 Hard·bundle 구성원)에
    // asset이 든 것이 있으면 그 기록에 붙고(우선순위를 올린다), 없으면 새 기록이다(끝난 기록에는
    // 붙지 않는다). 오류(표는 그대로): 다른 스레드 WrongThread, priority가 LoadPriority 값이 아님
    // InvalidArgument, 원천 고장 상태면 그 오류, 색인에 없음 NotFound, 같은 id 파일 둘
    // AlreadyExists, EditorOnly 클래스 InvalidArgument, 타입 조회·PrimaryAsset 판정 오류(새 기록일
    // 때만), 할당 실패.
    Result<AssetPrepareHandle> Begin(AssetId asset, LoadPriority priority) noexcept;

    // 준비 상태다: handle 실패가 있으면 Failed(그 error·diagnostic — 기록도 실패여도 handle 쪽),
    // 기록이 실패면 Failed(기록 error·diagnostic), 그 밖은 Pending(AS5d3 전에는 Ready가 없다).
    // 모르는 handle(범위 밖·놓음·세대 다름·다른 client)·다른 스레드는 platform::Fatal이다.
    AssetPrepareStatus Status(AssetPrepareHandle handle) const noexcept;

    // 관심을 놓는다. 그 기록에 붙은 handle이 모두 놓이면 기록을 버린다(쿠킹 전이면 쿠킹하지
    // 않는다). 모르는 handle·다른 스레드는 platform::Fatal이다.
    void Release(AssetPrepareHandle handle) noexcept;

    // 셸 색인 조회다. 오류: 다른 스레드 WrongThread, 논리 경로 형식 위반 InvalidArgument, 없음
    // NotFound, 같은 경로 파일 둘 AlreadyExists.
    Result<AssetId> FindByPath(StringView path) const noexcept;

    // 색인 대표 타입이다(EditorOnly 클래스도 답한다). 오류: 다른 스레드 WrongThread, 없음 NotFound,
    // 같은 id 파일 둘 AlreadyExists.
    Result<TypeId> AssetType(AssetId asset) const noexcept;

    // PrimaryAsset 판정과 bundle(이름 순, 구성원 AssetId 순)을 out에 채운다(out을 먼저 비운다 —
    // 실패하면 빈다). 오류: 다른 스레드 WrongThread, 없음 NotFound, 같은 id 파일 둘 AlreadyExists,
    // PrimaryAsset인데 형식이 틀린 bundle 태그 CorruptData, 판정 오류, 할당 실패.
    Result<void> PrimaryInfo(AssetId asset, AssetPrimaryInfo& out) const noexcept;

private:
    EditorAssetSource::Impl* source_;
};

} // namespace rocks
