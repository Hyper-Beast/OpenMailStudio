# OpenMailStudio — 무료 OST·PST 뷰어 및 OST에서 PST로 변환하는 도구

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · [繁體中文](../../docs/i18n/README.zh-TW.md) · [日本語](../../docs/i18n/README.ja-JP.md) · **한국어** · [Deutsch](../../docs/i18n/README.de-DE.md) · [Français](../../docs/i18n/README.fr-FR.md) · [Español](../../docs/i18n/README.es-ES.md) · [Italiano](../../docs/i18n/README.it-IT.md) · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio는 Windows x64용 **완전 무료 오픈 소스** 이메일 뷰어이자 OST를 PST로 변환하는 도구입니다. Outlook 설치, 메일 계정 로그인, 파일 업로드 없이 OST, PST, MSG, EML 파일을 오프라인에서 열 수 있습니다.

[개인정보 처리방침](../../store/windows/privacy.md) · [문제 신고](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ OpenMailStudio 개발 후원하기(선택 사항) · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![HTML 메일 미리 보기](../../docs/screenshots/02-message.png)

## Exchange 계정을 삭제한 후에도 OST 파일이나 예전 PST 백업을 열 수 있나요?

네. Outlook이나 기존 계정 없이 로컬 복사본을 바로 열 수 있습니다. 유니코드 OST(4 KiB 페이지를 사용하는 v36 포함)와 유니코드 PST(512바이트 페이지를 사용하는 v23)를 지원합니다. 구형 ANSI PST는 지원하지 않으며 서버에만 있는 메일은 읽을 수 없습니다.

메일 내보내기 건수에는 제한이 없습니다. 첨부 파일 하나의 크기 제한은 150 MiB입니다. [검색 및 내보내기 테스트 결과(영어)](../verification.md#what-did-the-tests-show) · [명령줄 변환 도구 OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## 시작하기

ZIP 파일의 압축을 모두 풀고 **OpenMailStudio.exe** 를 실행하세요. Microsoft Edge WebView2 Runtime이 필요합니다. 원본을 백업하고 보관 파일의 복사본을 여세요. 모든 화면은 영어 인터페이스와 가상 데이터로 촬영했습니다.

## 모든 기능이 무료인가요?

네. 모든 기능이 완전히 무료이며 앞으로도 유료화할 계획이 없습니다. 체험 기간이나 유료 잠금 기능이 없으며 구독과 제품 계정도 필요 없습니다. 후원은 선택 사항입니다. 로컬 MCP 서버도 무료입니다.

## Outlook 없이 무엇을 미리 볼 수 있나요?

표와 인라인 이미지가 있는 HTML 답장을 읽고 첨부된 메일을 별도 창에서 열 수 있습니다. 연락처, 그룹, 약속과 회의도 확인할 수 있습니다. 이미지를 확대하고 Windows 로컬 OCR로 텍스트를 복사하세요. 인식 언어는 설치된 언어 팩에 따라 다릅니다.

### 클래식 Outlook과 비교하면 메일이 어떻게 보이나요?

OpenMailStudio가 이어받은 렌더링 엔진을 개발할 때 세 차례에 걸쳐 메일 표본 **6,100건**을 클래식 Outlook과 비교했습니다. 로컬 시각 모델이 스크린샷 **9,257쌍**을 순서를 바꿔 가며 두 번씩 검토했습니다. 긴 메일은 여러 장으로 나뉘고 같은 메일이 여러 차례 포함될 수 있어 이 수치로 일치율을 계산할 수 없습니다.

[나란히 놓은 비교 이미지 4쌍과 이전 테스트 결과 보기(영어)](../verification.md#classic-outlook-rendering-tests)

## 여러 OST 및 PST 파일을 한 번에 검색하려면 어떻게 하나요?

**여러 사서함 검색**에 보관 파일을 추가하세요. 보낸 사람, 받는 사람, 제목을 검색하고 필요하면 본문도 포함하세요. 폴더, 날짜, 읽음 상태, 첨부 파일 이름으로 필터링하고 조건을 저장해 다시 쓸 수 있습니다. 캐시가 불완전하면 확인하지 못한 메일 수도 살펴보세요.

## 메일을 EML, MSG 또는 PDF로 저장하려면 어떻게 하나요?

메일을 하나 이상 선택하고 마우스 오른쪽 단추를 클릭하세요. 각각 저장하거나 하나의 PDF로 합칠 수 있습니다. PDF에는 읽을 수 있는 첨부 파일도 포함되므로 공유하기 전에 확인하세요. 폴더를 마우스 오른쪽 단추로 클릭하면 하위 폴더 포함 여부를 선택하고 EML이나 MSG로 내보낼 수 있습니다.

[![다른 이름으로 저장](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## 중복을 제외하고 첨부 파일을 일괄 추출할 수 있나요?

**첨부 파일 센터**에서 `*.pdf -draft`를 입력하면 이름에 draft가 있는 PDF를 제외합니다. 유형, 보낸 사람 또는 날짜로 필터링하고 원본 메일을 열 수 있습니다. 보낸 사람별 분류, 이름 변경, 동일한 내용 건너뛰기와 CSV 목록 내보내기를 지원합니다. 파일 이름과 메일 메타데이터만 검색하며 첨부 파일당 한도는 150 MiB입니다.

[![첨부 파일 센터](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## OST를 PST로 무료 변환하려면 어떻게 하나요?

사서함 전체를 선택하거나 폴더, 날짜, 보낸 사람, 키워드로 범위를 지정하세요. 새 PST에 쓴 다음 보고서를 확인하세요. 이어서 변환하려면 작업 파일을 보관하고 입력 파일, 설정, 대상 경로를 유지하세요. 캐시에 없는 메일은 변환으로 복원할 수 없습니다.

## PST 검사, 복구, 분할, 병합이 가능한가요?

읽기 전용 검사를 실행하거나 손상된 PST를 스캔해 검증된 메일을 새 PST에 저장할 수 있습니다. 일부만 복구될 수 있습니다. 날짜, 폴더, 크기로 분할하거나 중복을 건너뛰면서 병합할 수 있습니다. 쓰기 전에 계획을 확인하세요.

## Outlook 없이 손상된 OST 또는 PST에서 메일을 복구하려면 어떻게 하나요?

홈 화면에서 [**PST / OST 복구**](../usage.md#recover-messages-to-a-new-pst)를 열고 파일 사본을 선택하세요. 모든 복구 기능은 무료입니다. PC에서 파일을 검사한 뒤 원본을 변경하지 않고 결과를 새 PST에 저장할 수 있습니다.

- **엄격한 복구 · PST** 모드는 검증된 인덱스 참조만 따라갑니다. 손상된 PST에는 이 모드를 먼저 사용하세요.
- **심층 복구** 모드는 인덱스가 손상되거나 사라진 OST와 PST에서 온전한 데이터 블록을 찾습니다. 프로그램이 메일 간 연결 관계를 추정했다는 안내가 나오면 폴더와 첨부 파일을 확인하세요.

### OST 또는 PST에서 삭제한 메일도 복구할 수 있나요?

**삭제 메일 복구** 모드는 현재 폴더 목록에 없는 메일을 찾아 `Possibly deleted` 폴더에 따로 저장합니다. 이전 사본이 포함될 수 있습니다. 덮어쓴 데이터나 OST에 캐시된 적이 없는 메일은 해당 파일에서 복구할 수 없습니다. 불완전한 메일은 첨부 파일과 받는 사람 테이블을 제외하고 읽을 수 있는 본문만 따로 저장할 수도 있습니다.

### 심층 복구 결과는 OST/PST Studio와 비교해 어떤가요?

**31개 테스트 사례**(PST 25개, OST 6개)에서 출력 파일을 다시 열고 원본 메일과 대조했습니다. [소스 빌드](../verification.md#source-build-retest)는 **11개 사례**에서 OST/PST Studio보다 원본과 일치하는 메일이 많았고, **20개**에서는 같았습니다. 배포된 1.1.0 버전의 결과는 별도로 표시했습니다.

| 사례별 원본 메일 일치 여부 | OpenMailStudio · 소스 빌드 · 심층 복구 | OpenMailStudio 1.1.0 · 심층 복구 | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| 모두 일치 | 31 | 25 | 20 |
| 일부 일치 | 0 | 6 | 6 |
| 일치 없음 | 0 | 0 | 5 |

테스트에는 원본 파일 4개의 대조용 사본과 서로 다르게 손상시킨 사본을 사용했습니다. 이 결과로 삭제된 메일의 복구율을 추정할 수는 없습니다. [전체 31개 결과 및 테스트 방법(영어)](../verification.md#ost-and-pst-recovery-comparison)

## AI 도우미로 메일을 검색할 수 있나요?

[AI 설정 방법과 대화 예시 보기(영어)](../mcp-local.md)

> OpenMailStudio로 `D:\Mail\sample.pst`에서 지난달에 받은 PDF 첨부 파일을 찾아 우선 개수만 알려 주세요.

MCP에서 Codex, Claude Desktop 또는 DeepSeek Harness에 개별적으로 권한을 부여하세요. 검색, 결과 내보내기, 작업 검토 및 권한 취소가 가능합니다. 승인된 클라이언트는 열지 않은 보관 파일에도 접근할 수 있고 서비스 제공업체에 데이터를 보낼 수 있습니다. 일반 열람과 변환은 AI 없이 로컬에서 처리합니다.

## 외부 AI 서비스는 유료인가요?

OpenMailStudio를 사용하는 데 AI는 필요하지 않습니다. AI 클라이언트를 연결하면 제공업체가 구독료나 토큰 사용료를 청구할 수 있습니다. OpenMailStudio는 AI 크레딧을 제공하지 않습니다.

## 화면 예시

| 여러 사서함 검색 | 여러 사서함에서 첨부 파일 검색 |
| --- | --- |
| [![여러 사서함 검색](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![여러 사서함에서 첨부 파일 검색](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| 메일 일괄 내보내기 | 폴더 내보내기 |
| --- | --- |
| [![메일 일괄 내보내기](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![폴더 내보내기](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| PDF 및 이미지 검색 | 중복 첨부 파일 제외 및 저장 |
| --- | --- |
| [![PDF 및 이미지 검색](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![중복 첨부 파일 제외 및 저장](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| OST를 PST로 변환 | PST 복구 |
| --- | --- |
| [![OST를 PST로 변환](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![PST 복구](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| 홈 | 검색 필터 |
| --- | --- |
| [![홈](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![검색 필터](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## 빌드 및 테스트

Visual Studio 2022 또는 2026의 C++ 데스크톱 개발 도구, Windows SDK, CMake, Python 3.11 이상, Node.js 22.12 이상, WebView2 Runtime을 설치하세요. Microsoft.Web.WebView2 NuGet SDK를 아래 경로에 풀고 저장소 루트에서 PowerShell로 실행하세요.

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[사용 설명서](../../docs/usage.md) · [MCP 설정](../../docs/mcp-local.md) · [MCP 도구](../../docs/mcp-server.md) · [개발](../../DEVELOPMENT.md) · [변환 엔진](../../engine/README.md)

## 라이선스

앱 및 통합 엔진은 GPL-3.0-only에 따라 보증 없이 배포됩니다. [GPL-3.0-only](../../LICENSE) · [타사 고지](../../THIRD_PARTY_NOTICES.txt)
