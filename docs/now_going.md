# Molga Engine - 프로젝트 현황

> 갱신일: **2026-12-25**
> 확인 기준: branch `task-13.1-text-input-arbiter`(`system_manage` `e36b5fb`에서 분기). Task 13.1 `cf7032a`·`f184fdd`, Task 13.2 `6a7b24e`…`0902147`. 이전 기준: `fbfe841`까지 `origin/system_manage`에 push됨(`3ecbdaf`). 2026-12-25에 `system_manage`를 이 브랜치까지 fast-forward해 push하고 PR #28로 `main`에 병합했다. 그 전의 `main`은 `c7096dd`(PR #27)다.
> 검증 환경: **macOS arm64 / Metal**. Task 13.2 기준 Debug·Release 전체 suite 각각 **113/113**, ASan·UBSan은 13.2 실행 계획 §8.1의 13개 대상 13/13(2026-10-27). 2026-12-25 Debug 재실행은 **112/113**이다(아래 점검 참조). 아래 Linux 기록은 이전 실행의 이력이다.
> 이 문서는 진행 상태와 재개 지점의 요약이다. 승인된 설계와 실행 하위 계획을 대체하지 않는다.

## 현재 위치와 즉시 재개 지점

현재 개발의 중심은 SDL_GPU/Metal 렌더러 전환 이후의 **UI/Text Production Backbone**이다.
다국어 텍스트와 UI 레이아웃·렌더링 기반, `Task 12.1`의 입력 계획 및 포인터 소유권
보완, `Task 12.2`의 identity 기반 포커스·캡처·탐색·단일 이벤트 스크롤, 그리고
**`Task 12.3`의 실제 프레임 입력 경로(`UISystem::ProcessFrame`)까지 코드에 반영돼 있다.**
에디터 Game View와 standalone runtime의 UI 입력은 이제 이 하나의 순서 있는 루프를 지나며,
레거시 `ProcessInput` 경로는 삭제됐다.

**현재 위치: Task 13.2(EngineHost의 단일 순서 native 이벤트 벡터와 arbiter 소유) 구현·검토 완료(2026-10-27).**
13.1(`cf7032a` `f184fdd`)과 13.2(`6a7b24e`…`0902147`)는 PR #28로 `main`에 병합했다. 다음은
Task 13.3(엔진 소유 ImGui bridge가 arbiter를 따르게 하기)이다. 그 실행 계획은 Opus 계획 검토를 거쳐 확정돼 있고
([`execution/13.3-imgui-bridge-arbiter.md`](superpowers/plans/2026-08-20-ui-text/execution/13.3-imgui-bridge-arbiter.md)),
구현은 아직 시작하지 않았다. 그 뒤 Milestone 14 → 저작·마이그레이션(05) → 패키징(06) → qualification(07) 순서다.
13.2의 결정 D1–D10, 오케스트레이터의 D7 수정, 편차, 이월 항목은 하위 계획 04의
`Implementation record — Task 13.2`와 `execution/13.2-*.md`에 있다.

**13.2 이후 알아 둘 것.** 텍스트 이벤트는 이제 ingest 때 소유자 도장을 받는다. 그러나 production 코드에 arbiter
소유자 요청자가 아직 없고(D1), upstream ImGui 백엔드가 여전히 SDL 텍스트 입력을 직접 켜고 끈다. "SDL 텍스트
생명주기 호출자가 하나뿐"이라는 전역 조건은 13.3이 닫는다. 포커스된 Button은 Enter/Space/게임패드 South 누름으로
클릭된다. 단, 반복 키는 제외하고, 같은 오브젝트의 UISelectable에 포커스가 있을 때만이다(D7 수정).

Task 12.3은 `e93c2a8`…`ee0c8da`에 구현됐으나, macOS 전체 검증에서 smoke 회귀를 확인했다.
`4cbbf0d` 및 `c289455`에서는 통과하고 바로 다음 `981243f`부터 runtime exit 4로 실패했다.
Canvas와 버튼을 같은 오브젝트에 둔 픽스처가 새 스냅샷 경로에서 전체 뷰포트 크기가 되어
OptionButton이 TitleButton을 가렸다. 다섯 canvas root를 분리하고 기존 버튼/라벨을 자식으로 옮겼다.
ID·저작 rect·스크립트·실제 hit-test/ProcessFrame 경로는 유지했으며 production source는 바꾸지 않았다.

**MP3 디코더/환경 문제로 이 smoke 회귀를 분류했던 설명은 잘못됐다.** Linux에서 관찰한 decoder
rejection은 그 환경의 선행 blocker였을 뿐, macOS에서 확인한 원인은 `981243f`의 canvas-root occlusion이다.
수정 전 네 프리셋 모두 110/111, 수정 후 **Debug·Release·ASan·UBSan 각각 111/111** 통과했다.
`test_text`와 GPU/display 테스트도 모두 통과했다. 두 mutation을 실제 실패시킨 뒤 복원하여 재검증했다.
자세한 근거·명령·이행 기록은 하위 계획 04의 **Task 12.3 follow-up — smoke fixture canvas-root occlusion
(2026-10-25)** 절과 아래 최신 검증 표를 본다. Visible editor/IME 수동 qualification 완료를 뜻하지 않는다.
Task 12.2는 2026-10-18에 구현·검증을 마쳤다(커밋 `7f57c71`…`6c8431d`).
Task 11.3 Step 5e 스크롤 수렴성 amendment는 `c72ac61`에 반영돼 있다.

### 2026-12-25 점검 — Debug 재실행과 CI 상태

마지막 소스 변경은 `0902147`이며, 그 뒤 커밋은 문서와 Serena 설정뿐이다.

**Debug 전체 suite: 113개 중 112개 통과.** `ctest --preset debug -j 6`으로 1315초 걸렸다. `test_font_family`는
프리셋의 60초 제한에 걸렸고, 단독으로 다시 실행해도 60초를 넘겼다. 제한 없이 네 부분으로 나눠 실행하면
15케이스가 모두 통과한다(CPU 합계 약 92초). 이 테스트의 Debug 기록은 33초(09-09), 46초(10-01)로 늘어 왔고,
다른 긴 텍스트 테스트와 달리 `tests/CMakeLists.txt`에 `TIMEOUT 600`이 없었다. 병렬 실행에서 58.7초였던
`test_font_assets`도 같은 상태였다. Release·ASan·UBSan은 이번에 다시 실행하지 않았다.

**CI는 `main`에서 계속 실패하고 있었다.** PR #26(2026-10-02)과 PR #27(2026-10-18) 병합 실행은 7개 작업이 모두 실패했다.
PR #27 로그 기준으로 전부 Build 단계에서 멈춰 테스트는 실행되지 않았다.

- macOS·Linux·sanitizer: 엔진 저장소 체크아웃에 `lfs: true`가 없다. `resources/text/icudt78l.dat`가 133바이트
  LFS 포인터로 내려와 `cmake/VerifyTextDependencies.cmake`의 해시 검사가 실패한다. 임시 클론에서 LFS를 받으면
  계약 해시와 일치함을 확인했다.
- Windows: `cmake/TextDependencies.cmake`가 ICU의 POSIX `configure`를 직접 실행하며 Windows용 처리가 없다.

**같은 날 수정한 것.** 두 폰트 테스트에 `TIMEOUT 600`을 주고 함께 실행해 38.4초와 74.8초에 통과했다. CI의 엔진
체크아웃 네 곳에 `lfs: true`를 넣었다(서브모듈에는 LFS 필터가 없다). 효과는 아래 PR #28 실행에서 확인했다.
Windows의 ICU 빌드는 아직 고치지 않았다.

**PR #28의 첫 CI 실행**([실행 51741791453](https://github.com/Wingseter/molga-engine/actions/runs/51741791453), `456643e`).
LFS 수정은 효과가 있었다. macOS와 Linux 모두 ICU 데이터 검사와 빌드를 통과했다.

| 작업 | 결과 |
|---|---|
| macOS debug | 모든 단계 통과 |
| macOS release, ASan | 실행되지 않음. GitHub의 macOS 러너를 배정받지 못해 취소됨 |
| UBSan | 이 기록 시점에 실행 중. 최종 결과는 위 링크에서 확인한다 |
| Linux debug (GCC 15.2) | 단위 테스트 104개 중 2개 실패: `test_gpu_retirement`, `test_ui_render_clip` |
| Linux release (GCC 15.2) | 단위 테스트 104개 중 3개 실패: 위 2개와 `test_physics_query` |
| Windows | ICU `configure` 단계에서 빌드 실패(기존 문제) |

남은 일:

- [ ] `test_physics_query`가 Linux release에서만 실패하는 원인 조사. `tests/test_physics_query.cpp:190`에서 반지름 5인 원의
  중심 `{100, 120}`을 찍었는데 `Physics2D::OverlapPoint`가 원을 돌려주지 않는다. Linux debug와 macOS debug는 이번 실행에서,
  macOS release는 2026-10-27 로컬 전체 suite에서 통과했다.
- [ ] `test_gpu_retirement`와 `test_ui_render_clip`은 display가 없으면 실패하는데(`No available video device`) Linux 단위 테스트
  단계에 들어 있다. `xvfb-run`으로 돌리거나 그 단계에서 빼는 방법이 있고, 둘 다 아직 시도하지 않았다.
- [ ] Windows용 ICU 빌드.
- [ ] macOS release와 ASan은 CI를 다시 실행해야 결과를 알 수 있다.

**CI는 수동 실행 전용이다(2026-12-25 사용자 결정).** 실행이 오래 걸려 PR·병합 자동 실행을 껐다. 로컬 검증은
macOS뿐이므로 Linux·Windows 확인이 필요하면 GitHub Actions에서 `CI`를 직접 실행한다.

## 현재 권위와 지원 범위

Molga Engine은 C++17 기반의 2D 게임 엔진이며, SDL3 호스트 위에서 editor와
standalone runtime을 제공한다.

현재 UI/Text 작업의 권위 문서는 다음과 같다.

- 승인 설계: [`2026-08-20-ui-text-production-backbone-design.md`](plans/2026-08-20-ui-text-production-backbone-design.md)
- 마스터 계약·의존 순서·최종 승인 기준: [`2026-08-20-ui-text-production-backbone.md`](superpowers/plans/2026-08-20-ui-text-production-backbone.md)
- 실행 단계: [`01`](superpowers/plans/2026-08-20-ui-text/01-dependencies-unicode.md) → [`02`](superpowers/plans/2026-08-20-ui-text/02-font-shaping-layout.md) → [`03`](superpowers/plans/2026-08-20-ui-text/03-ui-layout-rendering.md) → [`04`](superpowers/plans/2026-08-20-ui-text/04-ui-interaction-ime.md) → [`05`](superpowers/plans/2026-08-20-ui-text/05-editor-authoring-migration.md) → [`06`](superpowers/plans/2026-08-20-ui-text/06-macos-package-policy.md) → [`07`](superpowers/plans/2026-08-20-ui-text/07-parity-qualification.md)

렌더러 전환의 선행 권위는
[`2026-08-16_sdlgpu_metal_production_renderer.md`](plan/2026-08-16_sdlgpu_metal_production_renderer.md)이며,
창·입력·게임패드·SDL 수명주기의 선행 기준은
[`2026-08-16_sdl3_platform_migration.md`](plan/2026-08-16_sdl3_platform_migration.md)다.

기존 렌더러 qualification의 기록상 생산 경계는 **SDL_GPU Metal on macOS 26.5.1 arm64**다.
이는 현재 UI/Text 전체의 qualification 완료를 뜻하지 않는다.
`CMAKE_OSX_DEPLOYMENT_TARGET=11.0`은 빌드 호환 목표일 뿐 macOS 11 실행 지원 증거가 아니다.
Linux Vulkan과 Windows D3D12의 기존 범위는 configure/build/unit/capability CI(2026-12-25부터 수동 실행)이며,
전체 pixel/package/editor E2E는 후속 qualification의 `NOT REQUIRED` 항목이다.
UI/Text의 color/variable-font rendering, native macOS accessibility bridge,
signing/notarization, Intel/Universal 2, Linux, Windows, older-macOS qualification은
현재 완료 범위로 주장하지 않는다.

## UI/Text 진행 상태

아래의 **반영됨**은 커밋·코드·하위 계획의 구현 기록을 뜻한다. 이번 점검에서 해당
단계의 모든 승인 기준을 새로 통과했다는 뜻은 아니다.

| 실행 단계 | 범위 | 상태 (2026-10-04 기준, 03행과 12.2행은 2026-10-18, 12.3행은 2026-10-19 갱신) |
|---|---|---|
| 01 · Milestone 1–3 | 고정 의존성, ICU 수명주기, Unicode 분석, 26.6 고정소수점 | 선행 구현과 테스트 존재 |
| 02 · Milestone 4–8 | 폰트·패밀리, shaping, atlas, 문단 배치·BiDi hit testing, 공통 텍스트 소비자 전환 | 반영됨. 하위 계획 종료 기록 존재 |
| 03 · Milestone 9–11 | UI identity·스키마, 레이아웃 스냅샷, 클리핑, 스크롤 상태 | 반영됨. Step 5e 수렴성 amendment는 2026-10-18에 `c72ac61`로 반영 |
| 04 · Task 12.1 | 순서 있는 UI 이벤트, 스냅샷 N 기준 타깃 계획·결과 합산 | `f9ac229`로 반영됨 |
| 12.1 포인터 소유권 amendment | 장식 UI의 조상 라우팅, 클릭 차단, self-or-ancestor 스크롤 연결 | `5c2fc17`로 반영됨 |
| 04 · Task 12.2 | identity 기반 포커스·캡처·탐색·단일 이벤트 스크롤 | 반영됨(2026-10-18). `7f57c71` `1717f46` `7aaf24d` `17263ee` `58f0b8c` `f1a5667` `b9c0444` `6c8431d`. 실제 프레임 경로 연결은 12.3 |
| 04 · Task 12.3 | `UISystem::ProcessFrame`과 실제 입력 경로 통합 | 반영됨. `fbfe841` smoke fixture 후속 수정·네 프리셋 111/111 검증 완료, Opus 구현 검토 승인(2026-10-25), system_manage fast-forward·push 완료 |
| 04 · Task 13.1 | 플랫폼 독립 텍스트 입력 arbiter(소유자 토큰·전이 값·전역 세대 할당기, SDL 호출 없음) | 반영됨(2026-10-26). `cf7032a` `f184fdd`. debug·release 전체 112/112, asan·ubsan 대상 통과, 테스트 23케이스/802단언 |
| 04 · Task 13.2 | host 단일 순서 native 벡터, 도장, SDL 어댑터(점↔픽셀), 순방향 IME 매핑, 포커스 Button 활성화 | 반영됨(2026-10-27). `6a7b24e`…`0902147`. debug·release 113/113, asan·ubsan 13/13, 변이 43개 전부 kill |
| 04 · Milestone 13–14 (13.3 이후) | ImGui bridge, 텍스트 편집·표시, 내부 접근성 트리 | 13.3 계획 확정, 구현 미착수 |
| 05 · Milestone 15 | UI/Text 에디터 저작과 명시적 legacy migration | 후속 작업 |
| 06 · Milestone 16–17 | macOS resource-root·font/dependency 검증·패키징 정책 | 후속 작업 |
| 07 · Milestone 18 | editor/runtime/copied app 일치, 성능·최종 qualification | 후속 작업 |

### 최근 반영 사항

공통 텍스트 소비자 전환은 `a0f8ddb`, 하위 계획 02 종료 기록은 `42b5025`에 있다.
`Task 12.1`은 스냅샷 N에 입력 타깃을 고정하고, 결과 합산 시 sequence·stage·타깃을
검증하는 기반을 추가했다. 컴포넌트 교체를 놓치던 레이아웃 캐시 identity와
canvas-root 활성 상태 관련 선행 결함도 이 작업의 구현 기록에서 닫혔다.

포인터 소유권 amendment는 장식용 라벨·이미지 위의 press/hover/release를 가장 가까운
상호작용 가능한 소유자로 라우팅한다. 소유자가 없거나 비상호작용/미게시 소유자에
막히면 뒤의 UI로 통과시키지 않는다. release가 스냅샷 N에서 캡처한 동일 identity로
라우팅될 때 클릭으로 판정하며, 스크롤 대상 목록은 자신의 scroll view 또는 조상부터
안쪽→바깥쪽 순서로 고정한다.

Task 12.2(2026-10-18)는 버튼의 hover/pressed/clicked 상태를 `{windowId,worldGeneration}`·전체
identity로 키를 잡는 프로세스 전역 표(`UIInteractionStateTable`)로 옮기고, 라우터를 클릭 판정의
유일한 권위로 만들었다(R7 종결). `UIFocusSystem`은 포커스·포인터 캡처·정리(교체/삭제/비활성/
상호작용 불가, 포인터 이탈, native focus loss, 월드 해제)와 스냅샷 N만 읽는 명시적/자동 방향
탐색을 담당하고, `UIScrollSystem::HandleEvent`는 한 계획의 고정된 self-or-ancestor 사슬을
안쪽부터 걸어 처음 소비한 대상과 ordinal을 보고한다. 보이는 상태가 실제로 바뀔 때만
`Advance(SemanticDirty)`를 한 번 획득하고, 소진되면 이전 상태를 유지한 채 Blocker를 한 번 보고한다.
상세·편차·mutation 기록은
[하위 계획 04](superpowers/plans/2026-08-20-ui-text/04-ui-interaction-ime.md)의
`Implementation record — Task 12.2 (2026-10-18)`에 있다.

Task 12.3(2026-10-19)은 `UISystem::ProcessFrame`을 UI 이벤트 벡터의 유일한 처리 루프로 만들었다.
호스트가 SDL 이벤트를 값(`NativeInputEvent`, 프로세스 전역 시퀀스)으로 모으고 소비자가 배치를 정확히 한 번
가져가며(`EngineHost::TakeNativeInputBatch`), `UISurfaceCoordinateMapping`이 창 픽셀을 캔버스 논리점으로
옮기고, `UIFixedTickClock`이 1/64초 tick을 만든다. `ProcessFrame`은 스냅샷 N 하나로 배치 전체를 계획한 뒤
이벤트마다 라우터→포커스→스크롤로 발송하고, 많아야 한 번 N+1을 게시한다. UI는 게시된 스냅샷으로만 그려지고
(Game View·runtime·Scene View), 버튼 색은 스냅샷 자신의 표면 `{창, 월드 세대}`에서만 읽힌다. Scene View
선택은 같은 스냅샷의 맨 위 hit 기록이다. 우클릭·중클릭은 hover만 만든다(주 버튼만 press/capture/click). Game View에서
포커스를 만든 클릭도 UI에 전달된다. 사용자 결정 Q1–Q6(2026-10-18)과 편차·검토 판정은
[하위 계획 04](superpowers/plans/2026-08-20-ui-text/04-ui-interaction-ime.md)의
`Implementation record — Task 12.3 (2026-10-19)`에 있다.

Step 5e amendment(2026-10-18)는 속도 감쇠를 0 방향 절단(`MulQ6TowardZero`)으로 바꾸고,
양수 감속률·복귀율의 최소 1 raw 바닥과 overscroll 보정의 `[1, |overscroll|]` 제한을
추가해 탄성/감속 재귀가 유한 tick 안에 정지하게 했다. settle clause와 이미 못 박힌
값은 바뀌지 않았다. 상세와 mutation 기록은
[하위 계획 03](superpowers/plans/2026-08-20-ui-text/03-ui-layout-rendering.md)의
`Implementation record — Step 5e amendment (2026-10-18)`에 있다.

### 실제 입력 경로 (Task 12.3 이후)

프레임 순서는 다음과 같다.

```text
host PollEvents  → NativeInputEvent 값(프로세스 전역 시퀀스)과 창별 씨앗을 배치에 쌓는다
프레임 소유자     → TakeNativeInputBatch()를 루프마다 정확히 한 번 (UI 월드가 없어도)
                 → MapNativeInputBatch(...) → UIFrameInput,  UIFixedTickClock → uiTicks
UISystem::ProcessFrame(world, input, textLayout, sink)
                 → 스냅샷 N 빌드 → Revalidate → 클릭 가장자리 정리 + 표/씨앗으로 계획 상태 설정
                 → 배치 시퀀스 검증 → 계획(PlanNext+ProjectEvent) → 발송(라우터→포커스→스크롤, 매번 Revalidate)
                 → tick 배치 검증·소비 → N+1 (많아야 한 번) 게시
프레임 소유자     → 스크립트 Update → GameOutputRenderer(request.uiSnapshot = N+1)
```

`UISystem::ProcessInput`, `UIPointerState`, `UIButton::ApplyPointerState`, 레거시 표면 키
`kLegacyPointerSurfaceWindow`, `UISystem::{capturedOwner_, capturedObjectId_, ResetPointerCapture}`와 레거시
즉시 `CollectRender(World&, …)`·`HitTest`는 삭제됐다. 상호작용 표의 쓰기 주체는 라우터와 `UIFocusSystem` 둘뿐이다.
스크립트 `Update`가 만든 UI 변경은 설계대로 한 프레임 뒤에 보인다(사용자 결정 Q4c).

macOS 등 display가 있는 환경에서만 확인할 수 있는 항목(실제 Game View/runtime 포인터·휠·키보드·게임패드,
분리 뷰포트, letterbox, 포커스를 만든 클릭, 스냅샷 렌더링)은 이번에 실행하지 못했다. 아래 검증 현황 참조.

근거: [`UISystem.h`](../src/UI/UISystem.h),
[`GameViewWindow.cpp`](../src/Editor/Windows/GameViewWindow.cpp),
[`runtime_main.cpp`](../src/runtime_main.cpp),
[`UISurfaceCoordinateMapping.h`](../src/UI/UISurfaceCoordinateMapping.h).

## 다음 작업과 이월 사항

### 1. Task 11.3 Step 5e — 승인된 스크롤 수렴성 amendment (완료, 2026-10-18, `c72ac61`)

권위: [하위 계획 03](superpowers/plans/2026-08-20-ui-text/03-ui-layout-rendering.md)의
`Resolution of the Step 5e decision (2026-10-01)`와 같은 문서의
`Implementation record — Step 5e amendment (2026-10-18)`.
`dac2b7e`는 결정 문서 커밋이고, 구현은 `c72ac61`이다.
대상은 `src/UI/UIScrollSystem.{h,cpp}`와 `tests/test_ui_scroll.cpp`다.

| 승인된 변경 | 구현 |
|---|---|
| 속도 감쇠에 한해 `MulQ6TowardZero` 사용 | 반영. 0이 아닌 고정점 제거 |
| 양수 deceleration rate의 decayStep을 최소 1 raw로 제한 | 반영. 감속률이 양수일 때만 바닥 1 |
| 양수 elasticity rate의 returnStep을 최소 1 raw로 제한 | 반영 |
| overscroll 보정량을 같은 부호로 최소 1 raw, 최대 overscroll 크기로 제한 | 반영 |

- [x] 승인된 네 가지 수식 변경을 구현하고 기존 hand fixture와 settle clause를 보존했다.
- [x] rate·초기 상태 격자(780 상태)가 1024 tick 안에 속도 0 및 합법 offset에 도달하는 수렴성 테스트를 추가·통과시켰다. 감속률 0은 승인 본문이 `retained = 64`를 유지하므로 격자에서 제외했다.
- [x] 변경을 각각 제거하는 mutation(M1a, M1b, M2, M2b, M3, M4, M4s, M5)이 모두 테스트를 실패시킨다.
- [x] `test_ui_scroll`이 완료까지 실행됐다: 51 cases / 70071 assertions 통과, ctest 54.6초(Linux GCC 13 Debug).

이전 점검에서 `test_ui_scroll`이 끝나지 않았던 것은 무한 루프나 ctest 시간제한이 아니라
에이전트 셸 명령의 55~65초 제한 때문이었다. 이 suite는 fixture마다 실제 텍스트 런타임을
세우므로 원래 50초대가 걸린다. `tests/CMakeLists.txt`의 `TIMEOUT 600`이 적용되므로
`ctest --preset debug`의 `--timeout 60`은 이 테스트에 걸리지 않는다.

### 2. Task 12.2 — 포커스·캡처·탐색·단일 이벤트 스크롤 (완료, 2026-10-18)

권위: [하위 계획 04](superpowers/plans/2026-08-20-ui-text/04-ui-interaction-ime.md)의
`Task 12.2`와 그 구현 기록. 계획의 단일 커밋 대신 8개 코드 커밋으로 반영됐다.

| 커밋 | 내용 |
|---|---|
| `7f57c71` | Step A: `UIInteractionStateTable`, `UIButton` getter가 표를 읽음, 레거시 `ApplyPointerState` 어댑터, `UISystem::OnWorldReleased` 회수 연결 |
| `1717f46` | Step B: 라우터가 hover·press·capture·click의 유일한 권위, `capturedPointerFromSnapshotN` |
| `7aaf24d` | 수정: 회수 경로 테스트, 레거시 hover 세대 이중 증가 제거, 소진 Blocker 1회, stale release 정리 |
| `17263ee` | Step C: `UIFocusSystem` 포커스·캡처·정리, `tests/test_ui_focus.cpp` |
| `58f0b8c` | Step D: 명시적/자동 방향 탐색, `UINavigationCandidateLess` |
| `f1a5667` | 수정: `Revalidate`의 다른 월드 스냅샷 방어, `ui.focus` 진단 사실당 1회 |
| `b9c0444` | Step E: `UIScrollSystem::HandleEvent`, `ScrollAxisOf` |
| `6c8431d` | 수정(ASan): `UIButton::ClearRuntimePointerState`가 `CaptureTarget` 대신 식별자를 직접 만든다 — `Objects()`를 제자리에서 비우는 도중의 `OnDisable`이 해제된 슬롯을 순회하지 않는다. 파괴된 버튼은 표 항목이 지워진다 |

- [x] 컴포넌트 교체·삭제·비활성·상호작용 불가·월드 해제·pointer departure·native focus loss가 정확한 전체 identity로 구분된다.
- [x] hover/pressed/clicked 상태가 router-owned 표로 이동했고 R7(두 클릭 권위, capture 상실 뒤 잔여 pressed)이 닫혔다.
- [x] 보이는 상태 변경은 세대를 정확히 한 번 올리고 no-op은 올리지 않으며, 소진 시 fail closed(Blocker 1회).
- [x] 스크롤 핸들러는 한 계획의 signed wheel/drag/axis 값을 보존하고 고정된 사슬을 안쪽부터 따라가 소비한 대상과 ordinal을 보고한다.
- [x] 실제 프레임 입력 경로 연결과 레거시 제거는 Task 12.3에서 끝났다(2026-10-19, 아래 §3).

사용자 결정(2026-10-18, 하위 계획 04 구현 기록에도 같은 날짜로 기록):

- **Q1** `UIInputEvent::control` 도메인은 엔진 enum이다: `Key` = `Input::KeyCode`,
  `GamepadButton` = `Input::GamepadButton`, `GamepadAxis` = `Input::GamepadAxis`.
  `PointerButton`은 Task 13.2에서 `Input::MouseButton`을 쓴다. 매핑은
  `UINavigationDirectionOf()`와 `ScrollAxisOf()` 두 함수에 격리했다.
- **Q2** 게임패드 스크롤은 **오른쪽 스틱만**(`RightX` 가로, `RightY` 세로). `LeftX`/`LeftY`/두 트리거는 무동작이며 테스트가 확인한다.
- **Q3** 드래그 스크롤은 상호작용 가능한 요소의 **캡처된 press**에서만 시작한다. 비상호작용 내용의 드래그 캡처는 15.3으로 미룬다. 캡처된 identity로 라우팅되는 release는 드래그 뒤에도 클릭한다(12.2에는 클릭 취소가 없다).
- **Q4** (a) 게임패드 스틱은 포커스를 옮기지 않는다 — 화살표 키와 D-pad만. (b) 포커스 요소 활성화(Enter/Space/게임패드 South → Click)는 12.2 밖이고 Task 13.2가 R10과 함께 맡는다. (c) 세대 소진은 fail closed(Press/Click/Focus 미전달, 이전 상태 유지, Blocker 1회). (d) 자동 탐색은 모드 `None` selectable을 목적지에서 제외하고, 모드 `None` 출발점은 목적지가 없다(포커스 유지, 진단 없음).
- 사용자 질문이 아닌 설계 §8.2 귀결: 사슬의 낡은 항목은 `ReferenceInvalid` 한 번과 함께 건너뛰고 바깥쪽으로 계속한다.

### 3. Task 12.3 — 실제 프레임 처리 통합 (완료, 2026-10-19)

권위: [하위 계획 04](superpowers/plans/2026-08-20-ui-text/04-ui-interaction-ime.md)의 `Task 12.3`과 그 구현 기록.
계획의 단일 커밋 대신 단계별 코드 8개 + 검토 후 수정 3개 커밋으로 반영됐다.

| 커밋 | 내용 |
|---|---|
| `e93c2a8` | Step 1: `NativeInputEvent` 값, 시퀀스 할당기, `EngineHost::TakeNativeInputBatch`, 창별 씨앗, SDL 번역 |
| `715ecbb` | Step 2: `UISurfaceCoordinateMapping`, `MapNativeInputBatch` |
| `b2e829e` | Step 3: `UIFixedTickClock`, `Time::GetElapsedNanoseconds` |
| `acb1b05` | 수정(1–3 검토): 밀도 조회 실패 시 씨앗 무효, 첫 프레임 경과 0, 배율 검증, tick 16개 상한(Q5) |
| `520a711` | Step 4: `UISystem::ProcessFrame`, `ClearClickedThisFrame`, 라우터의 표면 검사, 주 버튼만 press/capture/click |
| `a36ad58` | Step 5: 스냅샷으로만 렌더, Scene View 스냅샷 그리기·선택, `GameOutputRequest::uiSnapshot` |
| `43debe8` | 수정(4–5 검토): 테스트 강화·주석 |
| `c289455` | Step 6: Game View를 `ProcessFrame`으로 |
| `981243f` | Step 7: standalone runtime을 `ProcessFrame`으로(smoke 합성 클릭 포함) |
| `419c14e` | 수정(6–7 검토): 포커스를 만든 클릭 전달(Q6), 처리 표면이 바뀔 때 이전 표면에서 포인터 이탈 |
| `ee0c8da` | Step 8: 레거시 포인터 경로 삭제, `Build`가 스냅샷의 표면 색을 정확히 읽음 |

- [x] `ProcessFrame`이 ordered-event 벡터의 유일한 루프이고, 라우팅·포커스·스크롤은 배치 내내 N만 보며, N+1은 많아야 한 번 게시된다(`rg` 게이트 포함).
- [x] 배치 시퀀스·tick 장부가 표면별로 재생·역행을 거절하고 월드 세대 해제에 회수된다.
- [x] Game View와 runtime이 같은 경로를 쓰고, 렌더는 게시된 스냅샷만 소비한다.
- [x] 우클릭·중클릭은 hover만(R10), 12.2 이월(planning-state 씨앗, hover 조정, `Revalidate` 위치, `ClearClickedThisFrame`, 정확한 표면 색, 레거시 삭제)이 닫혔다.
- [x] `DecodeUtf8` 이월 의무는 레거시 `CollectRender` 삭제로 닫혔다(프로덕션 호출자 없음).
- [ ] 계획의 red gate(Step 2)와 `ctest --preset debug` "전부 통과"(Step 8), 단일 커밋(Step 9)은 그대로 수행되지 않았다.
- [ ] display가 필요한 항목(GUI·픽셀·smoke·e2e·host 이벤트 테스트)은 이 환경에서 실행하지 못했다.

사용자 결정(2026-10-18, 하위 계획 04 구현 기록에도 같은 날짜로 기록):

- **Q1** 13.2의 non-text ingest 부분집합을 12.3에서 구현(13.1/13.2의 이름·필드 그대로): 값 이벤트, 전역 시퀀스, `TakeNativeInputBatch`, 표면 씨앗, `WindowPixelToCanvas`. 텍스트 도장·arbiter·2인자 observer·sink 진단은 13.2.
- **Q2** 우클릭·중클릭(R10): 주(왼쪽) 버튼만. 그 밖의 버튼은 `PointerMotion`처럼 pointer+hover만 투사. R10은 13.2의 이월 목록에서 빠졌다.
- **Q3** Scene View 선택은 스냅샷 기반: `DrawUI`의 스냅샷에서 맨 위 hit 기록(그린 순서의 역순, rect ∩ `logicalClip`)을 고른다. 레거시 `HitTest`는 삭제.
- **Q4** (a) 씨앗은 권위의 모양: int32 창 물리 픽셀 = floor(점 × `SDL_GetWindowPixelDensity`), 검사 후 아니면 무효. (b) `UIButton::CurrentColor()` 유지(any-surface). (c) 스크립트 `Update` 변경은 한 프레임 뒤에 보인다; `ReflowDeferred`는 N+1 게시 뒤 얻은 무효화에만 보고, 프로덕션은 도달하지 않는다. (d) 창 없는 게임패드 이벤트는 `SDL_GetKeyboardFocus()`의 창으로 도장, 0이면 외부 이벤트.
- **Q5** `UIFixedTickClock`은 호출당 16 tick(0.25초) 상한. 초과분은 버리고 carry = total % Step. 권위 문서(상한 없음)와 다른, 사용자가 승인한 편차.
- **Q6** Game View에서 포커스를 만든 클릭을 UI에 전달한다(옛 느낌): 패널이 포커스가 없고 직전 프레임에 ImGui가 이미지 hover를 보고했다면, 첫 주 버튼 press와 그 뒤 이벤트를 전달하고 그 앞은 버린다. 같은 프레임에 ImGui가 포커스를 확인하지 않으면 기존 `LoseInputFocus` 경로가 capture를 풀어 뒤 배치의 release가 클릭이 되지 않는다(같은 배치 안의 press+release는 ImGui 판정 전에 발송된다).

### 4. 후속 작업: Milestone 13 — 13.1·13.2 완료, 다음 13.3

13.1(2026-10-26)과 13.2(2026-10-27)는 끝났다. 결과는 하위 계획 04의 `Implementation record — Task 13.1`과
`Implementation record — Task 13.2`에 있고, 12.3이 두 Task에 넘긴 항목은 같은 문서의 `Inherited from Task 12.3` 블록에 있다.

다음은 Task 13.3이다. 실행 계획
[`execution/13.3-imgui-bridge-arbiter.md`](superpowers/plans/2026-08-20-ui-text/execution/13.3-imgui-bridge-arbiter.md)이
확정돼 있고 구현은 시작하지 않았다. 13.2가 뒤 Task에 넘긴 전체 목록은 13.2 구현 기록의 "Carried forward"에 있다.

- **14.x / 07로 이월:** ImGui 팝업이 이미지를 덮는 경우 포인터 종류를 이미지 hover로 거르기(14.3), Game View 매핑이 직전 프레임의 배율·클립·원점을 쓴다(DPI 변경 시 한 프레임 어긋남), smoke 합성 입력은 씨앗이 없고 창 포커스 false, 14.1이 텍스트 핸들러를 `Revalidate` 앞에 넣는다, 07: 같은 월드의 두 표면이 스냅샷 칸을 프레임마다 번갈아 쓴다(성능), Game View와 같은 OS 창에 도킹된 Scene View는 Game View의 hover/pressed 색을 보인다, tick 상한, macOS 실행.
- **12.2에서 이월돼 소유자가 없는 항목(권위가 침묵):** 자동 탐색이 clip/mask로 가려진 기록을 고를 수 있음; `Revalidate`가 N이 더는 게시하지 않는 기록의 포커스를 유지; 버튼 아닌 컴포넌트의 죽은 identity는 `Revalidate`/월드 해제까지 남음.

### 5. 후속 단계의 주의점

포커스 요소의 활성화(Enter/Space/게임패드 South → Click, 사용자 결정 Q4b)는 13.2에서, 우클릭·중클릭 `R10`(주 버튼만)과
`PointerButton.control = Input::MouseButton`은 12.3에서 반영됐다(사용자 결정 Q2). `UIInputEvent::control`의
도메인(Key/GamepadButton/GamepadAxis/PointerButton = 엔진 enum)은 확정돼 14.1도 그대로 따른다.

`Task 14.1`은 `UISelectable` 없는 bare `UITextInput`이 포인터 포커스를 얻지 못하는
문제를 담당한다. `Task 15.3`의 ScrollView authoring preset에는 빈 viewport 영역에도
hit record를 게시하는 background image가 필요하다.

이후 IME 소유권 조정과 grapheme-safe 편집, 에디터 저작·undoable migration,
검증 실패 시 패키지 생성/시작을 막는 정책, editor/runtime/copied app parity를 순서대로
닫는다. 기존 패키징 기능이 있다는 사실을 새 UI/Text 패키징 정책의 완료로 간주하지 않는다.

## 기술 스택

| 항목 | 기술 |
|---|---|
| 언어 | C++17 |
| 빌드/테스트 | CMake 3.27+, CTest/doctest, Debug/Release/ASan/UBSan presets |
| 플랫폼 | SDL 3.4.14 static |
| 생산 그래픽스 | SDL_GPU/Metal 단일 backend |
| 셰이더 공급망 | HLSL descriptor → pinned SDL_shadercross host tool → MSL/SPIR-V/DXIL bundle |
| 에디터 UI | Dear ImGui Docking + `imgui_impl_sdl3` + `imgui_impl_sdlgpu3` |
| 텍스트 의존성 | pinned HarfBuzz 14.3.1, ICU4C 78.3 + `icudt78l.dat`, text-owned stb_truetype snapshot |
| 텍스트/UI 기반 | shared shaping/layout, glyph-ID atlas, validated signed 26.6 layout, immutable snapshots |
| 오디오 | miniaudio |
| 데이터/이미지 | nlohmann/json, stb_image |
| 선택 통합 | Marrow runtime via explicit `MOLGA_MARROW_DIR` |

OpenGL, GLAD, GLSL, OpenGL ImGui backend와 런타임 shader compilation은 active
code/build/package 경로에 포함하지 않는다. 자동 backend fallback이나 프로젝트별
graphics backend 선택도 제공하지 않는다.

텍스트 의존성은 vendored static 구성을 사용하며 normal configure/build에서 다운로드하지
않는다. 시스템 폰트 탐색과 CoreText fallback은 추가하지 않는다. authored 문자열은
byte-exact로 보존하고 Unicode 분석은 ICU, shaping은 HarfBuzz를 사용한다.

## 소스 구조

```text
src/
├── main.cpp                    # editor 진입점
├── runtime_main.cpp            # packaged runtime 진입점
├── Common/                     # 타입, 로깅, SHA-256, Fixed26_6
├── Core/                       # SDL host, scene, package/config/smoke report
├── Assets/                     # font artifact store, font/font-family assets
├── Text/                       # Unicode, dependency lifetime, shaping/layout/cache
├── Rendering/
│   ├── GraphicsDevice.*        # non-virtual facade+pImpl SDL_GPU RHI
│   ├── RenderTarget.*          # 명시적 attachment와 texture view
│   ├── Renderer.*              # frame streaming vertex/index draw
│   ├── ShaderBundle.*          # manifest/artifact/hash 검증
│   ├── Shader.*                # immutable bundle entry와 revision/layout
│   ├── Texture.*               # generation texture+sampler handles
│   ├── TextRenderer.*          # 공통 텍스트 서비스와 렌더 수집
│   ├── FontAtlas.*             # glyph-ID atlas
│   ├── GpuRetirementQueue.*    # GPU fence 기반 자원 회수
│   ├── GameOutputRenderer.*    # camera/output/fallback orchestration
│   └── Lighting/PostProcess/...# 2D lighting, shadow, ordered postfx
├── Editor/
│   ├── ImGuiLayer.*            # SDL3 + SDL_GPU backend
│   ├── ImGuiTextureBridge.*    # editor preview 전용 native bridge
│   └── Windows/                # Game/Scene/Animation 등 editor windows
├── ECS/Components/             # world/UI authored components, Marrow
├── Systems/                    # input, particle, audio
├── Physics/                    # collision/Box2D integration
├── Scripting/                  # native Script API v3와 package loader
├── UI/                         # identity, layout snapshots, render collector, scroll/router
├── Shaders/                    # HLSL source + schema-v1 descriptor
└── Tools/ShaderCompiler.cpp    # host-only molga_shaderc

external/
├── SDL/                        # pinned recursive submodule
├── imgui/                      # pinned docking submodule
├── SDL_shadercross/            # pinned recursive, offline tool 전용
├── harfbuzz/                   # pinned text dependency
├── icu/                        # pinned Unicode dependency
└── text/                       # text-owned rasterizer snapshot

resources/text/                # locked ICU data와 dependency contract
resources/licenses/            # text dependency notices/licenses
tests/                         # Debug에 등록된 CTest 113개 (2026-12-25 확인)
docs/                          # 현재 권위, 계획과 이력
```

## 실행 구조와 선행 구현

```text
CMakeLists.txt
├── molga_core (STATIC)         # backend-neutral engine API + SDL_GPU + Text/UI
├── molga_shaderc (HOST TOOL)   # HLSL bundle compiler; runtime에는 링크하지 않음
├── molga_engine (EXE)          # editor + ImGui SDL_GPU renderer
├── molga_runtime (EXE)         # standalone packaged player
└── tests/                      # unit, text/UI, GPU readback, editor/package smoke
```

### SDL host와 RHI

- `Bootstrap`이 SDL init, window, SDL_GPU device, engine subsystem 순으로 생성하고
  종료 시 GPU idle, resource, device, window, SDL 순으로 해제한다.
- `GraphicsDevice` public API에는 generation handle과 descriptor만 노출한다.
  `SDL_GPU*` native pointer는 editor 내부 `ImGuiTextureBridge` 밖으로 유출하지 않는다.
- `BeginFrame(WindowId)`는 `Acquired`, `Unavailable`, `Fatal`을 구분한다. minimized
  swapchain은 `Unavailable`, device loss는 보고 후 종료하며 backend 전환을 시도하지 않는다.
- move-only `FrameContext`가 upload, pass nesting, viewport/scissor, binding, draw와
  단일 submit/present를 소유한다. upload copy pass는 모든 render pass보다 앞선다.
- public 좌표, texture origin과 GPU readback은 top-left RGBA다.

### 2D 렌더 경로

- sprite, text atlas, tilemap chunk, particles, runtime UI, grid, picking과
  Marrow skeletal geometry가 동일한 SDL_GPU command stream을 사용한다.
- `Renderer`와 `SpriteBatcher`는 frame streaming vertex/index buffer와 stable
  shader/texture/material ID 기반 draw packet을 사용한다.
- camera별 shadow → world/HDR → lighting → ordered postfx ping-pong → global UI →
  presentation → ImGui 순으로 encode한다.
- postfx 실패는 해당 camera direct resolve, lighting 실패는 해당 camera unlit,
  shadow 실패는 해당 light unshadowed로 한정한다.
- pipeline cache key는 shader revision, vertex layout, blend/depth/raster,
  target format과 sample count를 포함한다.

### 셰이더와 material

- engine shader와 프로젝트 `Assets/Shaders/*.shader.json`은 schema v1 descriptor와
  HLSL source를 사용한다.
- `molga_shaderc`가 generated binding include, 16-byte aligned parameter layout,
  MSL 1.2/SPIR-V/DXIL, reflection JSON과 SHA-256 manifest를 만든다.
- 수동 HLSL `register`와 런타임 HLSL/GLSL compilation은 거부한다.
- editor의 Reload Shaders는 staging bundle을 전부 검증한 후 원자 교체하며,
  실패하면 last-good shader/pipeline을 유지한다.
- Material의 `shaderName`, blend와 Float/Vec4/Texture property schema는 유지한다.
  기존 custom GLSL은 자동 변환하지 않으며 HLSL descriptor로 수동 이식해야 한다.

### 에디터와 출력

- ImGui main draw data는 `ImGui_ImplSDLGPU3_PrepareDrawData` 이후 main swapchain
  render pass에 기록한다. detached viewport는 공식 SDL_GPU backend가 관리한다.
- Game View, Scene View와 Animation preview는 `ImGuiTextureBridge`만 사용한다.
- GameOutput request/result, per-camera fallback과 telemetry 계약은 유지한다.
- resize와 hot reload는 새 allocation 검증 후 교체하며 실패 시 last-good
  resource를 보존한다.

### 기존 package와 native Script ABI

- `game.json` schema v4는 `graphics.api=sdlgpu`, `driver=metal`,
  `shaderFormat=msl`, 축약 manifest 경로와 SHA-256을 기록한다.
- macOS package의 shader bundle에는 MSL artifact와 축약 manifest만 포함한다.
  HLSL, SPIR-V, DXIL, shader compiler와 GLSL은 포함하지 않는다.
- custom shader 누락, 중복, case collision, compile/hash/manifest 오류는 package
  생성을 중단한다.
- native Script API는 v3이며 이전 native script package는 새 헤더로 재빌드해야 한다.

이는 선행 패키징 기능의 설명이다. `Game.app/Contents/Resources`를 유일한 release
resource root로 삼고 font/dependency/notice/coverage를 검증하는 새 UI/Text 정책은
하위 계획 06–07의 후속 구현·qualification 대상이다.

### 기타 선행 기능

ECS component factory, hierarchy, JSON scene serialization, Camera2D,
sprite/spritesheet/animation, tilemap, particles, Box2D physics와 collision/trigger
callback, miniaudio effect/music, native script compile/hot reload,
docked editor의 hierarchy/inspector/project browser, standalone package builder와
smoke report가 존재한다. 이 기능 목록은 이번 갱신에서 전부 재검증한 목록이 아니다.

## 검증 현황과 완료 기준

### 2026-10-25 Task 12.3 후속 수정 — macOS arm64 전체 네 프리셋

검증 대상은 `d8551ad` + fixture/회귀 테스트 수정으로, 이후 수정 커밋 `fbfe841`에 그대로 기록했다. 각 프리셋에서
`cmake --preset <preset>` → `cmake --build --preset <preset> -j 10` →
`ctest --preset <preset> --output-on-failure`를 끝까지 실행했다. Configure/build/ctest 모두 exit 0,
테스트 제외나 sanitizer 억제 옵션 없음. Opus 구현 검토는 2026-10-25 승인됐다.

| 프리셋 | 통과 | CTest 보고 시간 | 스크립트 정수 시간 |
|---|---:|---:|---:|
| Debug | **111/111** | 950.13초 | 951초 |
| Release | **111/111** | 527.74초 | 527초 |
| ASan | **111/111** | 1126.45초 | 1127초 |
| UBSan | **111/111** | 1751.97초 | 1748초 |

시간 열은 각각 CTest elapsed와 `date +%s` 차이로, 서로 다른 clock 보고값을 보존했다.
Focused UI/runtime 10개도 10/10(exit 0, 66.30초), Release 단독 smoke `-V`는 1/1(exit 0, 13.01초).
로그에서 AddressSanitizer/LeakSanitizer/UBSan `runtime error:` 보고는 없었다.

Red gate: 수정 전 smoke ctest 8/runtime 4(21.42초) → 수정 후 exit 0(19.93초).
TitleButton 부모를 -1로 돌린 mutation은 `expected parent 1101, got -1`로 실패(exit 8, 9.80초),
unit child-parent를 제거한 mutation은 `hitTargets.size()` 0 != 2로 실패(exit 1).
둘 다 복원하고 smoke+unit 2/2(exit 0, 26.01초), 이어 전체 matrix를 통과했다.
새 부모/자식 구조의 editor object count=6, runtime count=4, UI component count=6이며,
두 UI scene transition·prefs/slot 저장·physics/audio/GPU 기존 smoke 조건도 그대로 통과했다.

이후 절은 날짜별 **역사적 실행 기록**이다. 그 당시의 미실행/실패 상태를 현재 상태와 혼동하지 않는다.
Linux MP3 거절 기록은 남기되, 이를 smoke 회귀 전체의 환경 원인으로 분류한 결론은 철회한다.
실제 macOS 회귀 경계는 `c289455` PASS → `981243f` FAIL이며 이번 fixture 수정으로 해소했다.

### 2026-10-19 Task 12.3 검증 — Linux GCC 13 Debug + UI ASan (당시 macOS 재실행 없음)

환경은 Linux, GCC 13, Debug(`build/debug`)와 ASan(`build/asan`)이다. 이 컨테이너에는 display/GPU가 없다
(`Failed to initialize SDL3: No available video device`). 아래는 `ee0c8da`(이후 소스 변경 없음)에서 실제로 실행한 결과다.

| 검증 | 관찰 결과 |
|---|---|
| `cmake --build --preset debug -j4` | 전체 트리 빌드, 오류 0 |
| 집중 테스트 `test_ui_frame` `test_ui_input` `test_ui_focus` `test_ui` `test_ui_layout` `test_ui_components` `test_game_view` `test_scene_runtime` `runtime_smoke` | 모두 통과. 케이스 수: `test_ui_frame` 22(신규), `test_ui_input` 76, `test_ui_focus` 17, `test_ui` 24, `test_game_view` 31(이전 13), `test_platform_sdl` 11(이전 4) |
| `build/debug/tests/test_platform_sdl --test-case="native translation*,the native sequence allocator*"` | 3 cases / 104 assertions 통과(display 불필요) |
| `test_rendering_sdlgpu` 소스 감사 케이스 | 통과(24 assertions). `EngineShutdown(host, sink)` 등 4개 카운트 불변 |
| `ctest --test-dir build/debug -L unit -LE "smoke\|pixel\|e2e"` | 102개 중 **99개 통과, 3개 실패**, 473.7초: `test_ui_render_clip`·`test_gpu_retirement`(video device 없음), `test_text`(`test_text.cpp:1312`, 기존 결함 — 이번 작업 중 한 번은 통과, 나머지는 실패하는 환경 의존) |
| `ctest --preset debug` (등록 111개, 프리셋 60초 제한) | **103개 통과, 8개 실패**, 950.5초. timeout으로 보고된 테스트 없음(`test_ui_scroll`은 `TIMEOUT 600`으로 통과). 실패: `test_ui_render_clip`·`test_gpu_retirement`·`test_rendering_sdlgpu`·`test_imgui_sdlgpu`·`test_platform_sdl`·`test_gpu_sdl`(display/GPU 필요), `test_text`(위), `smoke_end_to_end`(편집기 `--smoke-build`가 코드 3으로 종료: 픽스처 mp3를 오디오 디코더가 거절 — 당시 Linux의 관찰이며 기준선 비교 없음. 환경/기존 문제라는 분류는 철회: 2026-10-25 macOS에서 별도의 canvas-root occlusion 회귀를 확인·수정함) |
| ASan: `test_ui_frame` `test_ui_input` `test_ui_focus` `test_ui` `test_ui_scroll` `test_game_view` | 6/6 통과(`ASAN_OPTIONS=new_delete_type_mismatch=0`; `test_ui_scroll` 97.8초) |
| `rg` 게이트 | `ProcessInput(`·`ResetPointerCapture`·`ApplyPointerState`·`kLegacyPointerSurfaceWindow`·`UIPointerState`·`capturedOwner_`: 0건. `Drain(Text\|NativeText)\|PendingTextEvents`: 0건. `vector<.*PlannedUIEvent`: `src/UI/UISystem.cpp:244`만. `DecodeUtf8`: `Utf8.{h,cpp}`와 주석 2건. `orderedEvents`: `UIInputEvent.h`·`UISystem.cpp`·`UISurfaceCoordinateMapping.cpp`(배치 매핑이 벡터를 만들고 Q6 도우미가 자른다) |
| mutation | 이번 실행에서 `KeepFocusingPressSuffix` 8종·`PointerDepartureNeededOnSurfaceChange` 3종(각각 `test_game_view`의 지정 케이스를 실패시킴), `Build`가 any-surface/다른 창을 읽는 2종과 라우터가 다른 창에 쓰는 1종(각각 `test_ui_frame`의 색 케이스 2개를 실패시킴). 체크섬 백업으로 복원하고 전체 트리를 다시 빌드했다. 이전 단계의 mutation은 하위 계획 04의 기록 참조 |

**실행하지 못한 것(macOS/display 필요):** `EngineHost::PollEvents`/`TakeNativeInputBatch` 실제 SDL 이벤트 테스트(`test_platform_sdl`
host 케이스와 편집된 `test_imgui_sdlgpu`), `test_rendering_sdlgpu`의 UI 픽셀 케이스, `test_ui_render_clip`,
`test_gpu_retirement`, `editor_smoke`·`build_smoke`·`smoke_end_to_end`, 눈에 보이는 Game View/Scene View UI(임베드·분리 뷰포트,
Fit/100 %, letterbox), 포커스를 만든 클릭·분리 표면 이탈의 실제 동작(순수 판정 함수만 테스트), standalone runtime 포인터·휠·게임패드·키보드,
UBSan, Release, UI 밖 타깃의 ASan.

### 2026-10-18 Task 12.2 검증 — Linux GCC 13 Debug (macOS 재실행 없음)

환경은 Linux, GCC 13, Debug(`build/debug`, Ninja)다. 이 컨테이너에는 GPU 호스트가 없다
(`Failed to initialize SDL3: No available video device`). 아래는 이번 작업에서 실제로 실행한 결과다.

| 검증 | 관찰 결과 |
|---|---|
| `cmake --build --preset debug -j4` | 116/116, 종료 코드 0 |
| Step 8 게이트 `ctest --test-dir build/debug -R '^(test_ui_focus\|test_ui_input\|test_ui_scroll\|test_scene_serializer)$'` | 4/4 통과: `test_ui_focus` 5.2초(17 cases), `test_ui_input` 15.7초(73 cases, 이전 52), `test_ui_scroll` 54.6초(52 cases, 이전 51), `test_scene_serializer` 0.01초 |
| `test_ui` · `test_ui_layout` · `test_ui_components` · `test_scene_runtime` | 모두 통과(7.3초 · 7.8초 · 0.02초 · 0.02초). `test_ui`는 30 cases(이전 29) |
| `ctest --test-dir build/debug -L unit -LE "smoke\|pixel\|e2e"` | 101개 중 **98개 통과, 3개 실패**, 325초 |
| mutation 스폿 체크 | `f1a5667` 3종, Step E 5종 모두 지정한 테스트를 실패시킴. 하위 계획 04의 구현 기록 참조 |
| `rg` 게이트 | `orderedEvents`는 `UIFrameInput` 필드와 주석뿐, `Drain(Text\|NativeText)\|PendingTextEvents\|vector<.*PlannedUIEvent>`는 `src/UI src/Platform src/Core`에서 0건, `ApplyPointerState`는 `UIButton.*`·`UISystem.cpp`(레거시)·주석뿐 |

단위 suite 실패 3개는 이번 변경과 무관한 기존 실패다.

- `test_ui_render_clip`, `test_gpu_retirement` — GPU 호스트가 필요하다.
- `test_text` — **단독 실행(ctest)에서도 실패한다**: `test_text.cpp:1312`
  (`an authored family wins over a legacy single-face pick`). `-tc`로 그 케이스 하나만 고르면 통과한다.
  `c72ac61`에서 이미 존재한 결함이며 원인은 미확인이다. 별도로 추적한다.

**ASan(`build/asan`, 수정 커밋 `6c8431d` 이후):** `test_ui_focus`·`test_ui_input`·`test_ui`·`test_ui_scroll`
4/4 통과. `ASAN_OPTIONS=new_delete_type_mismatch=0`으로 실행했다 — 빌드 중 실행되는 서드파티 DXC 셰이더
컴파일러가 이 검사에 걸리기 때문이며, 누수 검사는 켜 두었다. 첫 ASan 실행이 `UIButton::OnDisable`의
heap-use-after-free(`World::Objects()`를 제자리에서 비우는 도중의 `World::FindById` 순회)를 찾았고 `6c8431d`가
고쳤다. 수정 뒤 Debug에서 `test_ui_input`(75 cases, 15.6초)·`test_ui_focus`(17 cases, 5.2초)를 다시 돌려
통과했다. 위 표의 나머지 수치는 `b9c0444` 기준이다.

**실행하지 않은 것:** Release, UBSan, macOS, 나머지 단위 suite의 ASan.

**별도 추적(기존 결함):** 같은 순회 문제가 스크립트에도 있다 — `GameObject::InvokeOnDisable`이
`ScriptInvocationBoundary::Resolve`를 거쳐 `World::FindById`를 부르므로, 장면 열기·프리팹 undo·`RemoveByIds`
꼬리 삭제가 두 번째 이후 오브젝트의 `Script`에서 해제된 슬롯을 읽을 수 있다. 12.2가 만든 결함이 아니며 별도 작업으로 다룬다.

### 2026-10-18 Step 5e amendment 검증 — Linux GCC 13 Debug (macOS 재실행 없음)

환경은 Linux, GCC 13, Debug(`build/debug`, Ninja)다. 이 컨테이너에는 display/Vulkan이 없다.
아래 2026-10-04 소절들은 당시 기록이며 이번 결과로 갱신하지 않았다.

| 검증 | 관찰 결과 |
|---|---|
| `ctest --test-dir build/debug -R '^test_ui_scroll$'` | 1/1 통과, 54.6초. doctest 51 cases / 70071 assertions, 실패 0 (mutation 복원 뒤 재실행 포함) |
| `ctest --test-dir build/debug -R '^(test_ui_layout\|test_ui_input)$'` | 2/2 통과, 합계 18.4초 (`test_ui_input` 10.5초) |
| Step 5e mutation 8종 | 모두 실패로 관찰됨. 표는 하위 계획 03의 구현 기록 |
| 느린 케이스 상위 (`-d`) | 2.90초, 2.81초, 2.07초, 2.06초. 새 수렴성 케이스 1.25초 |

오케스트레이터가 같은 Linux 환경에서 잰 기준선: 단위 suite
(`ctest -L unit -LE "smoke|pixel|e2e"`) **97/100 통과**. 실패 3개는 다음과 같다.

- `test_ui_render_clip`, `test_gpu_retirement` — GPU 호스트가 필요하다(이 컨테이너에는 display/Vulkan이 없다).
- `test_text` — `test_text.cpp:1312` assertion으로 실패한다. 이 기록 당시에는 "단독 실행은 통과"로
  적었으나 틀렸다: `test_text` 바이너리 전체는 단독으로 돌려도 실패하고, `-tc`로 그 케이스 하나만
  고를 때만 통과한다(Task 12.2 검증에서 재확인). `c72ac61`에 이미 존재한 결함이며 원인은 미확인,
  별도로 추적한다.

이번 변경과 별개로 GCC 13의 `-Wchanges-meaning` 때문에 `test_ui_input`/`test_ui_scroll`
fixture 접근자의 `World`를 한정한 수정 커밋 `dcd0deb`가 선행한다.
전체 Debug·Release·ASan·UBSan 통과와 macOS 결과는 이번에 확인하지 않았다.

### 2026-10-04 선행 코드 점검 기록 (당시 기준)

아래 build/test 결과는 사용자 제공 점검 보고와 기존 현황 문서에 기록된 같은 HEAD의
선행 실행 결과를 이관한 것이다. 당시 문서 보완에서 빌드·개별 테스트를 재실행해 얻은
결과가 아니다. 직접 다시 확인한 범위는 다음 소절에 별도로 기록한다.

| 검증 | 관찰 결과 | 해석 |
|---|---|---|
| `ctest --preset debug -N` | 109개 등록, 종료 코드 0 | 목록 확인일 뿐 통과 증거 아님 |
| `cmake --build --preset debug -j 4` | 약 66.7초 후 SIGTERM, 전체 빌드 미완료 | 성공으로 기록하지 않음. 컴파일 오류가 원인이라고도 단정하지 않음 |
| `cmake --build --preset debug --target test_ui_input test_ui_layout test_ui_scroll -j 4` | 세 타깃 빌드 성공, 종료 코드 0 | 해당 타깃 빌드만 확인 |
| UI 3종 선택 CTest 실행 | `test_ui_layout` 12.07초 통과 뒤 scroll 실행 중 55초 명령 제한 종료 | 선택 suite 전체 통과 아님 |
| `ctest --preset debug -R '^test_ui_input$' --output-on-failure` | 16.25초, 1/1 통과 | input 단독 통과 |
| `ctest --preset debug -R '^test_ui_scroll$' --output-on-failure` | 65초 명령 제한으로 SIGTERM, 완료 결과 없음 | 지연 원인 미확인. assertion 실패나 수렴성 결함과 동일시하지 않음 |
| 전체 Debug / Release / ASan / UBSan | 선행 점검의 전체 통과 결과 없음 | 당시 HEAD의 최종 qualification 미확인 |

### 2026-10-04 문서 보완에서 직접 재확인한 범위 (당시 기준)

| 확인 | 결과 | 범위의 한계 |
|---|---|---|
| 당시 workspace와 `git log -1` | `/Users/kwon/Workspace/C/molga-engine`, branch `system_manage`, HEAD `dab2f78` (2026-10-02, PR #26 병합) | 기존 현황의 기준점과 일치 |
| 승인 문서와 `UIScrollSystem::StepAxis` 대조 | 네 가지 수렴성 수정은 승인됐으나 당시 코드는 이전 반올림·최솟값 규칙 사용. 2026-10-18 `c72ac61`에서 반영됨 | 당시 구현 미반영을 재확인했으며 테스트 지연의 원인까지 확인한 것은 아님 |
| `ctest --preset debug -N` | 종료 코드 0, 등록된 테스트 109개 | 테스트 목록만 확인했으며 테스트 본체는 실행하지 않음 |

당시에는 진행 현황 문서만 보완했다. 엔진 빌드, input/layout/scroll 테스트 실행,
전체 Debug·Release·ASan·UBSan 재검증은 수행하지 않았다. 당시 인용한 통과 기록은
문서 보완의 새 통과 증거가 아니다.

### 과거 기록 — 현재 HEAD의 새 통과 증거와 구분

[하위 계획 04의 Task 12.1 구현 기록](superpowers/plans/2026-08-20-ui-text/04-ui-interaction-ime.md)은
2026-10-01 Debug 109/109 통과와 `test_ui_input`/`test_ui_layout`의 ASan·UBSan 통과를
기록한다. [하위 계획 03의 Task 11.3 구현 기록](superpowers/plans/2026-08-20-ui-text/03-ui-layout-rendering.md)은
2026-09-09 108/108 통과와 scroll/layout sanitizer 결과를 기록한다.
이전 문서의 83개는 렌더러 단계의 과거 기준이며 현재 등록 수가 아니다.

### 테스트 범위와 승격 게이트

RHI unit은 stale handle, usage, pass order/nesting, pipeline key, upload
alignment/overflow, failed resize last-good와 shader reload atomicity를 다룬다.
GPU readback fixture는 top-left RGBA와 channel tolerance를 사용하고 sprite/UV/blend,
grid, Korean text, tilemap/particle, split/PIP, UI-after-world, postfx/HDR, normal map,
hard shadow, pinned Marrow fixture를 포함한다. platform/capability tests는 SDL event,
focus, window/HiDPI와 GPU capability를 다룬다.
`smoke_end_to_end`는 editor build → package → runtime 실행과 schema/hash,
render/pass counters, physics probe, final pixel report를 검증한다.
텍스트·UI 테스트는 의존성·폰트·Unicode·shaping/layout·atlas·identity·snapshot·clip·scroll·input으로 확장돼 있다.

선행 렌더러 승격 게이트는 macOS Debug/Release 전체 suite, ASan/UBSan의 GUI package E2E
제외 suite와 validation error 0이었다. UI/Text 전체 완료 여부는 마스터 및 하위 계획 07의
최신 acceptance matrix와 fresh Debug/Release/ASan/UBSan 증거로 판단한다.
기존 build directory, 체크박스, 이전 통과 수만으로 완료 처리하지 않는다.

기존 렌더러 성능 report의 120-frame warm-up/600-frame 측정은 당시 비차단 지표였다.
이 정책을 현재 UI/Text에 그대로 적용하지 않는다. UI/Text의 승인된 성능 게이트와
editor/runtime/copied app parity 증거는 하위 계획 07의 최종 qualification 대상이다.

## 최근 기준 커밋과 작업 트리

| 커밋 | 날짜 | 의미 |
|---|---|---|
| `0902147` | 2026-10-27 | Task 13.2 마지막 수정: 시퀀스 소진 시 집계 입력을 정확히 한 번 해제 |
| `69297c0` | 2026-10-26 | 수정: 포커스된 버튼은 자신의 selectable을 통해서만 활성화(D7) |
| `6a7b24e` | 2026-10-26 | Task 13.2 시작: 검사된 SDL 텍스트 입력 플랫폼 경계 |
| `cf7032a` | 2026-10-26 | Task 13.1: 텍스트 입력 arbiter |
| `fbfe841` | 2026-10-25 | 수정: smoke fixture의 canvas root 분리 |
| `580e0f0` | 2026-10-19 | Task 12.3 구현 기록(하위 계획 04)과 이 현황 문서 갱신 |
| `ee0c8da` | 2026-10-19 | Task 12.3 Step 8: 레거시 포인터 경로 삭제, 정확한 표면 버튼 색 |
| `419c14e` | 2026-10-19 | 수정(6–7 검토): 포커스를 만든 클릭 전달(Q6), 처리 표면 변경 시 이전 표면 이탈 |
| `981243f` | 2026-10-18 | Task 12.3 Step 7: standalone runtime이 `ProcessFrame` 사용 |
| `c289455` | 2026-10-18 | Task 12.3 Step 6: Game View가 `ProcessFrame` 사용 |
| `43debe8` | 2026-10-18 | 수정(4–5 검토): 프레임 테스트 강화·주석 |
| `a36ad58` | 2026-10-18 | Task 12.3 Step 5: 스냅샷으로만 UI 렌더, Scene View 스냅샷 선택 |
| `520a711` | 2026-10-18 | Task 12.3 Step 4: `UISystem::ProcessFrame` |
| `acb1b05` | 2026-10-18 | 수정(1–3 검토): 씨앗·첫 프레임 경과·배율 검증·tick 상한 |
| `b2e829e` | 2026-10-18 | Task 12.3 Step 3: `UIFixedTickClock` |
| `715ecbb` | 2026-10-18 | Task 12.3 Step 2: `UISurfaceCoordinateMapping`, 배치 → `UIFrameInput` |
| `e93c2a8` | 2026-10-18 | Task 12.3 Step 1: 네이티브 입력 값·전역 시퀀스·`TakeNativeInputBatch` |
| `5221344` | 2026-10-18 | Task 12.2 ASan 실행 기록과 버튼 정리 수정(`6c8431d`) 문서화 |
| `b2d2403` | 2026-10-18 | Task 12.2 구현 기록(하위 계획 04)과 이 현황 문서 갱신 |
| `b9c0444` | 2026-10-18 | Task 12.2 Step E: `UIScrollSystem::HandleEvent` 한 이벤트 스크롤 |
| `f1a5667` | 2026-10-18 | 수정: `Revalidate`의 다른 월드 스냅샷 방어, `ui.focus` 진단 사실당 1회 |
| `58f0b8c` | 2026-10-18 | Task 12.2 Step D: 명시적/자동 방향 탐색 |
| `17263ee` | 2026-10-18 | Task 12.2 Step C: `UIFocusSystem` 포커스·캡처 상태 |
| `7aaf24d` | 2026-10-18 | 수정: 회수 경로·레거시 hover 세대·소진 Blocker 1회 |
| `1717f46` | 2026-10-18 | Task 12.2 Step B: 라우터가 hover/press/click의 유일한 권위 |
| `7f57c71` | 2026-10-18 | Task 12.2 Step A: 버튼 포인터 상태를 표면 키 표로 이동 |
| `c72ac61` | 2026-10-18 | Task 11.3 Step 5e 수렴성 amendment 구현·테스트·구현 기록 |
| `dcd0deb` | 2026-10-18 | GCC 13 `-Wchanges-meaning` 대응: UI test fixture 접근자의 `World` 한정 |
| `c7096dd` | 2026-10-18 | PR #27 병합 |
| `dab2f78` | 2026-10-02 | PR #26 병합, 2026-10-04 현황 확인 HEAD |
| `5c2fc17` | 2026-10-02 | 비상호작용 UI의 nearest-interactable-owner 라우팅 구현 |
| `dac2b7e` | 2026-10-01 | Step 5e 수렴성 수정 결정 문서화 — 구현은 2026-10-18 `c72ac61` |
| `f9ac229` | 2026-10-01 | Task 12.1 ordered events와 snapshot-N target planning |
| `e740457` | 2026-09-09 | Task 11.3 identity-keyed scroll state |
| `428aa69` | 2026-09-09 | render queue/GPU pass의 snapshot scissor 적용 |

SDL3 platform의 선행 commit은 `dd2cc4b`다. SDL_GPU/Metal Stage 2의 구현·로컬
qualification은 기존 기준선의 이력이며 현재 UI/Text 작업의 완료를 의미하지 않는다.

2026-12-25 점검에서 미커밋 상태였던 `.serena/project.yml`의 자동 생성 양식 변경은 `796d23e`로 커밋했다.

2026-10-04 문서 보완 때는 `docs/now_going.md`만 고쳤고 코드 수정, 설계 결정, commit/push는 하지 않았다.
당시 작업 트리에는 `.serena/project.yml`과 이 문서의 미커밋 변경이 먼저 있었다.
