# RUNBOOK — QNX Global Hackathon 제출까지

작성 2026-12-12 · 프로젝트 `contests/qnx-hackathon/` (ParkGate RT)
마감 **2026-12-16(수) 04:00 KST** (공식: 12/15 14:00 EST). Devpost 제출은 본인이 직접.

---

## 0. 지금 어디까지 되어 있나

여기까지는 이 저장소에 다 들어 있습니다. QNX 없이도 검증됩니다.

- QNX 8.0용 C 소스 (resource manager, devctl, pulse 타이머, SCHED_FIFO, priority inheritance, watchdog)
- 단위 테스트 1,118개 통과, 통합 테스트 7/7 통과 (Linux 이식계층으로 실제 실행)
- QNX 빌드용 `Makefile`(qcc), QEMU 이미지 스크립트, 부팅 자동 시작 스니펫
- 영문 README·제출문·3분 영상 대본·코랩·레드팀 리뷰

남은 일은 **QNX에서 실제로 빌드·실행하고 그 화면을 영상으로 남기는 것** 하나입니다.
이 저장소에는 QNX SDP가 들어 있지 않습니다. 아래 1~3단계로 본인 계정에 설치한 뒤 4단계부터 진행하세요.

| 단계 | 누가 | 시간 | 없으면 |
|---|---|---|---|
| 1. myQNX 가입 + QNX Everywhere 라이선스 신청 | 본인 | 10분 (+승인 대기) | 제출 불가 |
| 2. WSL2 Ubuntu + 빌드 도구 | 본인 | 20분 | 제출 불가 |
| 3. SDP 8.0 설치 (약 5GB) | 본인 | 20~40분 | 제출 불가 |
| 4. `make`로 QNX 빌드 | 본인 | 2분 | — |
| 5. QEMU 부팅 + 바이너리 복사 | 본인 | 10분 | — |
| 6. 동작·측정 확인 | 본인 | 15분 | — |
| 7. 3분 영상 촬영·업로드 | 본인 | 40분 | 제출 불가 |
| 8. GitHub 공개 저장소 푸시 | 본인 | 10분 | 제출 불가 |
| 9. Devpost 제출 | 본인 | 15분 | — |

**라이선스 승인이 늦어질 수 있으므로 1단계를 지금 바로 하는 것이 가장 중요합니다.**
승인 메일이 오면 2~3단계는 명령 복붙이라 30분이면 끝납니다.

---

## 1. myQNX 가입 + QNX Everywhere 라이선스 (10분)

1. <https://qnx.software/en/developers/get-started/qnx-everywhere> 접속
2. **Create a myQNX account** → 이메일 인증
3. 같은 페이지에서 **QNX Everywhere license form** 작성 (비상업/개인 용도)
4. 승인되면 라이선스 키가 메일로 옵니다. **이 키를 보관하세요.**

> 라이선스는 무료이고 카드 정보는 필요 없습니다. 상업적 사용은 안 되지만 이 해커톤 제출은 비상업 개인 프로젝트라 해당됩니다.

---

## 2. WSL2 Ubuntu 준비 (20분, 이미 있으면 생략)

Windows PowerShell(관리자):

```powershell
wsl --install -d Ubuntu-24.04
```

재부팅 후 Ubuntu를 열고:

```bash
sudo apt update
sudo apt install -y build-essential qemu-system-x86 openssh-client unzip curl
```

> SDP 8.0은 **x86-64 Linux(glibc)와 Windows만** 호스트로 지원합니다. Mac이면 x86_64 Ubuntu VM이 필요합니다. QEMU 타깃은 **Ubuntu 호스트**에서만 공식 지원됩니다.
>
> WSL2에서 QEMU를 돌릴 때는 중첩 가상화가 켜져 있어야 KVM을 씁니다. 아니면 TCG로 돌아가 수치가 나쁘게 나옵니다. 확인: `ls /dev/kvm`. Windows에서 `C:\Users\<사용자>\.wslconfig`에 `[wsl2]\nnestedVirtualization=true`를 넣고 `wsl --shutdown`.

---

## 3. QNX Software Center + SDP 8.0 설치 (20~40분)

### 3-1. 설치 프로그램 받기 (브라우저, 로그인 상태)

1. <https://www.qnx.com/download/group.html?programid=29178> (myQNX 로그인 필요)
2. **QNX Software Center 2.0.4 - Linux Hosts** → `qnx-setup-2.0.4-202501021438-linux.run` (약 100MB)
3. 다운로드 폴더에서 실행:

```bash
mkdir -p ~/qnxinstall
cd ~/Downloads
chmod +x qnx-setup-*.run
./qnx-setup-*.run force-override disable-auto-start agree-to-license-terms ~/qnxinstall
Q=$(find ~/qnxinstall -name qnxsoftwarecenter_clt | head -1)
echo "$Q"                       # 예: ~/qnxinstall/qnxsoftwarecenter/qt/qnxsoftwarecenter_clt
```

### 3-2. 라이선스 활성화 + 베이스라인 설치

```bash
Q=~/qnxinstall/qnxsoftwarecenter/qt/qnxsoftwarecenter_clt   # 3-1에서 확인한 경로

# (a) 이미 배포된 라이선스를 이 계정으로 동기화 (비밀번호 불필요)
"$Q" -syncLicenseKeys -activateAll -listLicenseKeys

# (b) (a)가 비어 있으면 라이선스 키를 직접 넣는다 (myQNX License Manager에서 확인)
"$Q" -addLicenseKey "$QNX_SDP80_LICENSE_KEY"

# (c) 전체 미러 → 베이스라인. -mirrorBaseline만 하면 target/quickstart 패키지가 안 보인다
"$Q" -mirror
"$Q" -installBaseline com.qnx.qnx800 -destination ~/qnx800
"$Q" -installPackage com.qnx.qnx800.quickstart.qemu -destination ~/qnx800

echo 'source ~/qnx800/qnxsdp-env.sh' >> ~/.bashrc
source ~/qnx800/qnxsdp-env.sh
```

확인:

```bash
qcc -V                      # gcc_ntox86_64 등이 보여야 함
which mkqnximage
ls ~/.qnx/license/licenses  # 라이선스 파일이 여기 있어야 qcc가 동작
```

> 실패했을 때 실제로 많이 나오는 원인 (2026-11에 같은 경로를 밟은 공개 후기 기준):
> - **CLI 로그인이 안 되는데 웹 로그인은 된다** → QSC 2.0.4의 내부 로그인이 API 세션을 못 만드는 경우가 있습니다. 위 (a)/(b) 라이선스 키 경로가 이를 우회합니다. 웹에서 `https://www.qnx.com/swcenter/api/1/licenseKeys/` 를 열면 실제 키(`XXXX-XXXX-...` 5블록)를 볼 수 있습니다(시리얼 번호와 다름).
> - **`qcc: You don't have a valid license`** → QSC의 JVM이 다른 `user.home`에 라이선스를 풀었을 수 있습니다. `~/.qnx/license/licenses`에 파일이 있는지 보고, 없으면 `-syncLicenseKeys -activateAll`을 빌드와 같은 사용자로 다시 실행하세요.
> - `-mirrorBaseline qnx800`만 하면 `mkqnximage`용 BSP가 보이지 않습니다. `-mirror`로 전체를 받으세요(수 GB, 20~40분).

### 3-3. 한 번에 끝내기 (빌드 + QEMU + 증거 + 측정)

SDP 설치가 끝났으면 나머지는 스크립트 하나로 끝납니다:

```bash
cd ~/parkgate-rt
sh scripts/qnx-lastmile.sh
```

이 스크립트가 `evidence/build-qnx.log`, `evidence/qnx-run.log`, `evidence/qemu-run.log`를 만들고 측정 표를 출력합니다. 아래 4~6단계는 스크립트가 실패했을 때의 수동 절차입니다.

---

## 4. QNX 빌드 (2분)

```bash
cd ~/parkgate-rt          # 저장소를 clone한 위치
source ~/qnx800/qnxsdp-env.sh
make clean
make 2>&1 | tee evidence/build-qnx.log
file parklock parkctl
```

- `file` 결과의 interpreter가 `/usr/lib/ldqnx-64.so.2`여야 합니다. `/lib64/ld-linux-x86-64.so.2`면 Linux용으로 빌드된 것입니다(`-V` 변형 누락).
- `qcc -V`에 `gcc_ntox86_64`가 없으면, 출력된 x86_64 변형 이름을 `QNX_VARIANT=`로 넘기세요.
- 이 로그를 `evidence/build-qnx.log`로 커밋하면 심사위원이 빌드를 확인할 수 있습니다.

---

## 5. QEMU 부팅 + 복사 (10분)

```bash
cd ~/parkgate-rt
build/qemu.sh image
```

이 스크립트가 하는 일:
1. `~/qnx-images/parkgate`에 QEMU 이미지 생성 (`--cpu=2 --ram=2G`)
2. headless로 부팅
3. 게스트 IP 확인 후 `parklock`, `parkctl`을 `/data`로 복사

수동으로 하려면:

```bash
# SSH 키가 없으면 먼저 만듭니다 (공개키 경로를 --ssh-ident에 넣습니다)
[ -f ~/.ssh/id_ed25519.pub ] || ssh-keygen -t ed25519 -N "" -f ~/.ssh/id_ed25519

mkdir -p ~/qnx-images/parkgate && cd ~/qnx-images/parkgate
mkqnximage --type=qemu --arch=x86_64 --hostname=parkgate \
           --ssh-ident="$HOME/.ssh/id_ed25519.pub" --cpu=2 --ram=2G --build
mkqnximage --type=qemu --run=-h
mkqnximage --type=qemu --getip          # 예: 172.31.1.11
scp ~/parkgate-rt/parklock ~/parkgate-rt/parkctl root@<IP>:/data/
```

> 이미지의 root 비밀번호는 `root`입니다. `--ssh-ident`에는 **공개키** 경로를 넣습니다.

---

## 6. 동작 확인 (15분) — 영상에 그대로 나올 장면

```bash
ssh root@<IP>
uname -a                       # QNX ... 8.0.0 ... x86_64
/data/parklock --duration=180 --quiet > /data/parkgate.log 2>&1 &
ls -l /dev/parkctl             # 리소스 매니저가 붙은 증거
/data/parkctl info
/data/parkctl status
```

정상 시나리오:

```bash
/data/parkctl sim --scenario=arrival        # 열림 → dwell → 닫힘
/data/parkctl sim --scenario=obstruction    # 닫히는 중 빔 → 즉시 역전
```

워치독(가장 중요한 장면):

```bash
/data/parkctl event stall:250
/data/parkctl status            # fail-safe: watchdog, alarm ON, gate OPEN
/data/parkctl fault none        # 복구
```

스레드 우선순위 증거:

```bash
pidin | grep parklock           # 첫 열이 PID
pidin -p <PID>                  # control 62, supervisor 65 확인
```

측정:

```bash
/data/measure.sh                # 표를 RESULTS.md에 붙여 넣기
```

> `measure.sh`를 쓰려면 `measure.sh`도 `/data`로 복사해야 합니다. 또는 저장소에서 `scp scripts/measure.sh root@<IP>:/data/` 후 `sh /data/measure.sh`.

---

## 7. (선택) 부팅 자동 시작 — QNX 보너스 증거

```bash
cd ~/parkgate-rt
build/install-snippets.sh ~/qnx-images/parkgate
```

`/system/bin`에 바이너리가 들어가고 `startup.sh` 끝에서 자동 실행됩니다. 재부팅 후:

```bash
ssh root@<IP> 'ls -l /dev/parkctl; tail -5 /data/parkgate.log'
```

> 스니펫 형식이 SDP 버전에 따라 다를 수 있습니다. 실패하면 이 단계는 건너뛰어도 제출에 지장 없습니다(나머지 QNX 증거는 충분합니다).

---

## 8. 3분 영상 (40분)

`DEMO_SCRIPT.md`의 샷 리스트를 그대로 따르면 됩니다. 핵심:

- 첫 10초에 **QNX 화면 + 게이트 동작**이 보여야 합니다 (규정: 대상 기기에서 동작하는 장면)
- 1분: 정상 사이클
- 1분 30초: 빔 차단 → 역전 (지연 수치를 화면에)
- 2분: 워치독 fail-safe
- 2분 30초: 부하 상황 RT on/off 비교 표
- 마지막: 저장소·코랩 주소

촬영 팁:
- 터미널 폰트 18pt 이상, 창 100x30
- `parkctl watch`를 한 창에 띄워 두면 수치가 계속 보입니다
- 소리는 나레이션 또는 무음 + 자막 (제3자 음악·상표 금지)
- YouTube **공개(Public)** 업로드, 3분 미만 확인

---

## 9. GitHub 공개 저장소 (10분)

```bash
cd ~/parkgate-rt
git init -b main
git add .
git commit -m "ParkGate RT: deterministic parking gate interlock for QNX 8.0"
gh repo create parkgate-rt --public --source=. --push
```

그 다음 GitHub 저장소 화면에서:
- **About**에 라이선스가 `MIT`로 보이는지 확인 (LICENSE 파일이 최상단에 있어야 함)
- 설명: `Deterministic parking-gate interlock and bay-occupancy controller for QNX 8.0`

> 공개 저장소가 처음이면 `gh auth login`이 필요할 수 있습니다. 공개 게시 여부와 시점은 본인이 정하세요.

---

## 10. Devpost 제출 (15분) — 마지막은 직접

1. <https://qnx.devpost.com/> → **Join Hackathon** (Devpost 계정 필요)
2. **Enter a Submission**:
   - Project name: `ParkGate RT`
   - Tagline: `A deterministic parking-gate interlock for QNX 8.0`
   - Category: **Automotive & Mobility**
   - Repository URL: 위 GitHub 주소
   - Video URL: YouTube 공개 링크
   - Description: `SUBMISSION.md`의 영문 본문 붙여넣기
   - Built with: `C, QNX 8.0, QNX SDP 8.0, QEMU, POSIX threads, devctl, resource manager`
   - **Best Codelab/Tutorial URL**: `SUBMISSION.md`의 코랩 URL (공개된 `docs/CODELAB.md` 링크)
3. **Submit**은 본인이 직접 누릅니다.

> 마감 **12/16 04:00 KST**. 12/15 20:00 KST까지 제출을 끝내는 것을 권합니다. Devpost는 마감 직전에 느려집니다.

---

## 11. 문제 해결

| 증상 | 원인 | 해결 |
|---|---|---|
| `qcc: command not found` | 환경변수 미적용 | `source ~/qnx800/qnxsdp-env.sh` |
| `resmgr_attach: No such file or directory` | 부팅 직후 `/dev` 준비 전 | 몇 초 뒤 재실행. `ls /dev` 확인 |
| `parkctl: cannot connect` | `parklock` 미실행 | `/data/parklock &` 먼저 |
| `pthread_setschedparam: Permission denied` | 권한 부족 | root로 실행 (이미지 기본 root) |
| 바이너리가 실행 안 됨 (`not found`) | Linux용으로 빌드됨 | `file` 확인, `qcc -V gcc_ntox86_64` |
| `mkqnximage`가 `startup-qemu-virt` 못 찾음 | aarch64 BSP 패키지 누락 | x86_64로 진행 (기본) 또는 `com.qnx.qnx800.target.qemuvirt` 설치 |
| 영상에서 수치가 안 보임 | 폰트가 작음 | 폰트 18pt, 창 100x30 |
| 라이선스 승인 지연 | 수동 심사 | 12/13까지 안 오면 QNX 포럼/Discord에 문의, 동시에 12/14까지 대기 |

---

## 12. 제출 체크리스트 (마감 24시간 전 / 6시간 전)

- [ ] `evidence/build-qnx.log`에 QNX 빌드 로그가 있고, `file` 결과가 QNX
- [ ] `RESULTS.md`의 QNX 표가 실제 측정값으로 채워짐 (꾸며내지 않음)
- [ ] GitHub 저장소 공개 + About에 Apache-2.0 라이선스 노출 (LICENSE · NOTICE 확인)
- [ ] README 최상단에 영상 링크
- [ ] YouTube 영상 3분 미만, **공개**, 대상 기기 화면 포함
- [ ] Devpost 카테고리 **Automotive & Mobility** 선택
- [ ] 코랩 URL 필드 입력 (`docs/CODELAB.md`)
- [ ] 개인정보(전화번호·주소·실제 사업 정보)가 저장소·영상에 없음
- [ ] 마감 시각 KST 재확인: 2026-12-16 04:00

---

## 13. 시간이 없을 때 우선순위

1. **QNX에서 한 번이라도 실행되는 화면** (없으면 Stage 1 탈락)
2. **3분 영상** (규정 필수, 심사 4항목 중 Presentation)
3. **공개 저장소 + README** (기술 구현 증거)
4. 측정 표·코랩 (보너스 상금)
5. 부팅 자동 시작·커널 트레이스 (가점 요소)
